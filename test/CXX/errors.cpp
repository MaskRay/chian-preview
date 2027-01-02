// Wrong programs, and names that could mean a skipped template.
// RUN: seq 96 | xargs -I{} sh -c 'lamvil -std=c++20 -w -fno-clang -DN={} -c %s -o /dev/null 2>&1 | grep -m1 error: | sed "s/.*error: /{}: /; s/ [^ ]*errors.cpp://"' | FileCheck %s
namespace a { int x; int f(int); }
namespace b { int x; int f(int); }
template <class T> T twice(T x) { return x + x; }
int twice(int);
enum E { e0 };
enum class S { s0 };
int over(int, double);
int over(double, int);
int ref(int &);
#if N == 2
int v = a::y;
// CHECK: 2: no member named 'y' in {{(namespace )?}}'a'
#elif N == 3
int f() { return twice("", 1); }
// CHECK: 3: no matching function for call to 'twice'
#elif N == 4
int f() { return over(1, 1); }
// CHECK: 4: call to 'over' is ambiguous
#elif N == 5
int f() { return ref(1); }
// CHECK: 5: no matching function for call to 'ref' (arguments: (int))
#elif N == 6
E f() { return 1; }
// CHECK: 6: cannot initialize return object of type 'E' with an rvalue of type 'int'
#elif N == 7
int f() { return S::s0; }
// CHECK: 7: cannot initialize return object of type 'int' with an rvalue of type 'S'
#elif N == 8
int *f(void *p) { return p; }
// CHECK: 8: cannot initialize return object of type 'int *' with an lvalue of type 'void *'
#elif N == 9
int *f(const int *p) { return static_cast<int *>(p); }
// CHECK: 9: static_cast from 'const int *' to 'int *' is not allowed
#elif N == 10
int over(int, double) { return 0; } double over(int, double);
// CHECK: 10: functions that differ only in their return type cannot be overloaded ('double (int, double)' and 'int (int, double)')
#elif N == 11
int a::g(int) { return 0; }
// CHECK: 11: out-of-line definition of 'g' does not match any declaration
#elif N == 12
int &r;
// CHECK: 12: declaration of reference variable 'r' requires an initializer
#elif N == 13
int f() { return over("", 1); }
// CHECK: 13: no matching function for call to 'over'
#elif N == 14
int g(); int f() { constexpr int v = g(); return v; }
// CHECK: 14: constexpr variable 'v' must be initialized by a constant expression (call of a function that is not constexpr: 'g')
#elif N == 15
struct C { C(int); }; C c;
// CHECK: 15: no matching {{function for call to|constructor for initialization of}} 'C'
#elif N == 16
struct C { C(const C &) = delete; C(); }; void g(C); void f(C &c) { g(c); }
// CHECK: 16: call to deleted constructor of 'C'
#elif N == 17
struct C { void m(); }; void f(const C &c) { c.m(); }
// CHECK: 17: no matching function for call to 'm' (arguments: ())
#elif N == 19
struct C { explicit C(int); }; void f() { C c = 1; }
// CHECK: 19: no viable conversion from 'int' to 'C'
#elif N == 21
struct A { A(int); }; struct B { B(int); }; int o(A); int o(B); int f() { return o(1); }
// CHECK: 21: call to 'o' is ambiguous
#elif N == 22
struct C { ~C() = delete; }; void f() { C c; }
// CHECK: 22: attempt to use a deleted function
#elif N == 23
struct C { void m(); }; void C::n() {}
// CHECK: 23: out-of-line definition of 'n' does not match any declaration
#elif N == 24
struct C { const int k; C() : k(1) {} }; void f(C &a, C &b) { a = b; }
// CHECK: 24: object of type 'C' cannot be assigned because its copy assignment operator is implicitly deleted
#elif N == 25
struct A { virtual void f() final; }; struct B : A { void f(); };
// CHECK: 25: declaration of 'f' overrides a 'final' function
#elif N == 26
struct A { virtual void f(); }; struct B : A { void f() const override; };
// CHECK: 26: {{only virtual member functions can be|non-virtual member function}} marked 'override'
#elif N == 27
struct A { virtual int f() = 0; }; struct B : A {}; void f() { B b; }
// CHECK: 27: allocating an object of abstract class type 'B'
#elif N == 28
struct A {}; struct B : A {}; struct C : A {}; struct D : B, C {}; A *f(D *d) { return d; }
// CHECK: 28: ambiguous conversion from derived class 'D' to base class 'A'
#elif N == 29
struct A final {}; struct B : A {};
// CHECK: 29: base 'A' is marked 'final'
#elif N == 30
struct A {}; struct B : virtual A {}; B *f(A *a) { return static_cast<B *>(a); }
// CHECK: 30: cannot cast 'A' to 'B' via virtual base
#elif N == 31
struct A { int x; }; struct B { int x; }; struct C : A, B {}; int f(C &c) { return c.x; }
// CHECK: 31: member 'x' found in multiple base classes of different types
#elif N == 32
struct A {}; struct B : A {}; B *f(A *a) { return a; }
// CHECK: 32: cannot initialize return object of type 'B *' with an lvalue of type 'A *'
#elif N == 33
struct A { virtual int f(); }; struct B : A { long f(); };
// CHECK: 33: virtual function 'f' has a different return type ('long') than the function it overrides
#elif N == 35
struct A { int x; }; struct B : A {}; int A::*f(int B::*p) { return p; }
// CHECK: 35: cannot initialize return object of type 'int A::*' with an lvalue of type 'int B::*'
#elif N == 36
struct A { void f(); }; void g(const A &a, void (A::*p)()) { (a.*p)(); }
// CHECK: 36: the pointed-to function drops the qualifiers of the object
#elif N == 37
struct A { void f(); }; void g(A &a) { a.f; }
// CHECK: 37: reference to non-static member function must be called
#elif N == 38
struct A {}; struct B : A {}; B *f(A *a) { return dynamic_cast<B *>(a); }
// CHECK: 38: 'A' is not polymorphic
#elif N == 40
struct A { A(A &); }; struct B { A a; }; B f(const B &b) { return b; }
// CHECK: 40: no matching {{function for call to|constructor for initialization of}} 'B'
#elif N == 41
struct A { A(); ~A(); }; union U { A a; int i; }; void f() { U u; }
// CHECK: 41: call to implicitly-deleted default constructor of 'U'
#elif N == 42
struct A { int f(); }; int f(A a) { return a.A::g(); }
// CHECK: 42: no member named 'g' in 'A'
#elif N == 43
struct A { A(); A(A); };
// CHECK: 43: copy constructor must pass its first argument by reference
#elif N == 45
struct A { static int f(int = g()); static int g(int = f()); }; int x() { return A::f(); }
// CHECK: 45: recursive evaluation of a default argument
#elif N == 46
struct A { int f(); }; typedef int (*F)(A *); F f(A *a, int (A::*p)()) { return (F)(a->*p); }
// CHECK: 46: reference to non-static member function must be called
#elif N == 47
struct A { void f(int = 0); }; void g() { void (A::*p)(int) = A::f; }
// CHECK: 47: reference to non-static member function must be called
#elif N == 51
void f() { try {} }
// CHECK: 51: expected 'catch'
#elif N == 53
void f() { try {} catch (int &&) {} }
// CHECK: 53: cannot catch exceptions by rvalue reference
#elif N == 54
void f(); int g(bool b) { return b ? f() : 1; }
// CHECK: 54: left operand to ? is 'void', but right operand is 'int'
#elif N == 56
struct I; void f() { try {} catch (I &) {} }
// CHECK: 56: cannot catch incomplete type 'I'
#elif N == 57
void f(int a) { [] { return a; }; }
// CHECK: 57: variable 'a' cannot be implicitly captured in a lambda with no capture-default specified
#elif N == 58
int g; void f() { [g] {}; }
// CHECK: 58: 'g' cannot be captured because it does not have automatic storage duration
#elif N == 59
void f(int a) { [a] { a = 1; }; }
// CHECK: 59: cannot assign to a variable captured by copy in a non-mutable lambda
#elif N == 60
void f(int a) { [a, &a] {}; }
// CHECK: 60: 'a' can appear only once in a capture list
#elif N == 61
void f(int a) { int (*p)() = [a] { return a; }; }
// CHECK: 61: no viable conversion from '(lambda)' to 'int (*)()'
#elif N == 62
auto f(bool b) { if (b) return 1; return 2.0; }
// CHECK: 62: 'auto' in return type deduced as 'double' here but deduced as 'int' in earlier return statement
#elif N == 63
auto f() { return {1, 2}; }
// CHECK: 63: cannot deduce return type from initializer list
#elif N == 64
struct P { int a, b; } p; void f() { auto [x] = p; }
// CHECK: 64: type 'P' binds to 2 elements, but only 1 name was provided
#elif N == 66
int f(int a) { return 0; } int x = [] { return f(this); }();
// CHECK: 66: 'this' cannot be implicitly captured in this context
#elif N == 67
void f(void *p) { p + 1; }
// CHECK: 67: arithmetic on a pointer to void
#elif N == 68
int i = sizeof(void);
// CHECK: 68: invalid application of 'sizeof' to an incomplete type 'void'
#elif N == 69
template <class T> concept C = sizeof(T) == 1; template <C T> struct A {}; A<int> a1;
// CHECK: 69: constraints not satisfied for 'A<int>'
#elif N == 70
template <class T> concept C = sizeof(T) == 1; template <C T> int v = 1; int i = v<int>;
// CHECK: 70: constraints not satisfied for 'v<int>'
#elif N == 72
template <class T> concept C = sizeof(T) == 1; int f(C auto x) { return x; } int i = f(1);
// CHECK: 72: no matching function for call to 'f'
#elif N == 73
template <class T> int f(T) requires (sizeof(T) > 1) { return 1; } template <class T> int f(T) requires (sizeof(T) > 2) { return 2; } int i = f(1);
// CHECK: 73: call to 'f' is ambiguous
#elif N == 74
template <class T> struct A { void f() requires (sizeof(T) == 1) {} }; void f(A<int> a) { a.f(); }
// CHECK: 74: no matching function for call to 'f'
#elif N == 75
int f(); constinit int x = f();
// CHECK: 75: variable does not have a constant initializer (call of a function that is not constexpr: 'f')
#elif N == 76
consteval int f(int x) { return x; } int g(int y) { return f(y); }
// CHECK: 76: call to consteval function is not a constant expression (read of a variable that is no constant: 'y')
#elif N == 77
int v asm("x") = 1, w asm("x") = 2;
// CHECK: 77: definition with the same name as another one: 'x' is not supported yet
#elif N == 78
template <class T> constexpr int f(const T *p) { return p[0]; } template <int> struct A {};
template <class T> void g(A<f((const T *)"1")>) {} template <class T> void g(A<f((const T *)"2")>) {}
void h() { g<char>(A<'1'>()); g<char>(A<'2'>()); }
// CHECK: 78: definition with the same name as another one: '_Z1gIcEv1AIXcl1fcvPKT_LA2_KcEEEE' is not supported yet
#elif N == 79
union U { int a, b; }; struct W { int U::*p; }; template <W> int f() { return 1; } int i = f<W{&U::a}>() + f<W{&U::b}>();
// CHECK: 79: template argument with a value of this type is not supported yet
#elif N == 80
union U { int a, b; }; constexpr int U::*p[] = {&U::b}; template <int U::*> int f() { return 1; } int i = f<p[0]>();
// CHECK: 80: template argument with a union is not supported yet
#elif N == 81
struct P { int P::*p; int a, b; }; template <P> int f() { return 1; } int i = f<P{&P::a}>() + f<P{&P::b}>(); int j = k;
// CHECK: 81: use of undeclared identifier 'k'
#elif N == 82
int i = '';
// CHECK: 82: empty character constant
#elif N == 83
#if u'ab'
#endif
// CHECK: 83: Unicode character literals may not contain multiple characters
#elif N == 84
int operator""_x(const char *); template <char...> int operator""_x(); int i = 1_x;
// CHECK: 84: call to 'operator""_x' is ambiguous
#elif N == 85
struct B { B(short); }; struct C : B { using B::B; C(long); } c(0);
// CHECK: 85: call to constructor of 'C' is ambiguous
#elif N == 86
consteval int f(int i) { return i / (i - 1); } struct Q { int a = f(1); Q() {} } q;
// CHECK: 86: call to consteval function is not a constant expression
#elif N == 87
struct Q { int _, _; } q; int i = q._;
// CHECK: 87: ambiguous reference to placeholder '_'
#elif N == 88
struct Q { union { int _; }; int _; Q() : _(1) {} };
// CHECK: 88: ambiguous reference to placeholder '_'
#elif N == 89
struct Q { int _, _; } q{._ = 1};
// CHECK: 89: ambiguous reference to placeholder '_'
#elif N == 90
int *p = new int[1](1, 2);
// CHECK: 90: excess elements in array initializer
#elif N == 91
struct Q { bool operator==(const Q &) const; bool operator==(int) const &&; operator int() const; }; const Q q; bool is_same = q == Q();
// CHECK: 91: use of overloaded operator '==' is ambiguous
#elif N == 92
struct P { P(int = 0); }; struct Q : virtual P {}; struct R : virtual P, Q { R() : P(1) {} }; struct T : P, Q { T() : P(1) {} };
// CHECK: 92: base class initializer 'P' names both a direct base class and an inherited virtual base class
#elif N == 93
struct Q { template <class T> int f(T *); template <class T> long f(T); template <class T> int f(T); template <class U> int f(U); };
// CHECK: 93: class member cannot be redeclared
#elif N == 94
template <class X> struct Q { template <class T> int f(T *) const; template <class T> int f(T) const; template <class T> static int f(T); };
// CHECK: 94: static and non-static member functions with the same parameter types cannot be overloaded
#elif N == 95
enum Q { q = -1, r = ~0ul };
// CHECK: 95: no integral type can represent all the enumerator values
#elif N == 96
enum Q { q = ~0ul, r };
// CHECK: 96: no integral type can represent all the enumerator values
#endif
