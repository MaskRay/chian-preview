// RUN: %S/Inputs/verify.py %s -std=c++20
// RUN: not lamvil++ -fno-clang -std=c++20 -ferror-limit=0 -DLAMVIL_ONLY -c %s -o /dev/null 2>&1 | FileCheck %s
// Conversion functions: access, using-declarations, explicit calls.
namespace access {
struct P0 {
  operator char *();
  operator int();
};
struct P1 : private P0 {};
struct P2 : P0 {
private:
  operator int();
};
char *p1(P1 p) { return p; } // expected-error {{'operator char *' is a private member of 'access::P0}}
int p2(P2 p) { return p; } // expected-error {{'operator int' is a private member of 'access::P2}}
int p3(P2 p) {
  P0 &q = p;
  return q;
}
int p4(P1 p) {
  int i(p); // expected-error {{'operator int' is a private member of 'access::P0}}
  if (p) // expected-error {{'operator int' is a private member of 'access::P0}}
    return 1;
  return p + 1; // expected-error {{'operator int' is a private member of 'access::P0}}
}
struct P3 {
protected:
  operator int();
};
int p5(P3 p) { return p; } // expected-error {{'operator int' is a protected member of 'access::P3}}
struct P4 : P3 {
  int m() { return *this; }
  using P3::operator int;
};
int p6(P4 p) { return p; }
struct F0 {
  int a;
  void f();
  static int s;
};
struct F1 : private F0 {};
struct F2 : F0 {
private:
  using F0::a;
};
struct F3 : protected F0 {};
void p7(F1 a, F2 b, F3 c) {
  a.a = 1; // expected-error {{'a' is a private member of 'access::F0}}
  a.f(); // expected-error {{'f' is a private member of 'access::F0}}
  a.s = 1; // expected-error {{'s' is a private member of 'access::F0}}
  c.a = 1; // expected-error {{'a' is a protected member of 'access::F0}}
  F1::s; // expected-error {{'s' is a private member of 'access::F0}}
}
struct G {
private:
  G(int);
  ~G();
  G();
};
G *p9() { return new G; } // expected-error {{calling a private constructor of class 'access::G}}
} // namespace access
namespace packs {
struct X {
  operator X *();
  operator int();
};
struct Y {
  operator Y *();
};
template <class... T> struct A : T... {
  using T::operator T *...;
};
struct Z {
  template <class U> operator U() const;
  operator long();
};
template <class... T> struct B : Z, T... {
  using Z::operator long;
};
void f(A<X, Y> a) {
  X *x = a;
  Y *y = a;
  x = a.operator X *();
  y = a.operator Y *();
}
struct D : X {
  using X::operator X *;
};
X *q = D().operator X *();
struct P0 {
  operator int();
  operator char *();
  operator int() const;
};
struct P1 : private P0 {
  using P0::operator int;
};
int p1(P1 p, const P1 &c) { return p + c; }
char *p2(P1 p) { return p; } // expected-error {{'operator char *' is a private member of 'packs::P0}}
} // namespace packs
namespace bases {
struct X {
  operator X *();
};
struct Y {
  operator Y *();
};
template <class... T> struct A : T... {
  using T::operator T *...;
};
template <class... T> struct B : T... {};
template <class... T> struct C : T... {
  using T::T...;
};
void f(A<X, Y> a, B<X, Y> b, C<X, Y> c) {
  X *x;
  x = b.operator X *();
  x = c.operator X *();
}
namespace N {
struct V {
  operator V *();
};
void g(A<V> a, B<V> b, C<V> c) {
  V *v;
  v = a.operator V *();
  v = b.operator V *();
  v = c.operator V *();
}
} // namespace N
} // namespace bases
// A reference to a type with more qualifiers inside binds a temporary, but no object that is there.
namespace related {
typedef const int *P;
struct Object {
  operator int *&&();
};
struct Value {
  operator int *();
};
void f(int *q, volatile int *v, int **qq) {
  P &&r1 = +q;
  P &&r2 = static_cast<int *&&>(q);
  P &&r3 = Value();
  const int *const *&&r4 = +qq;
  P &&e1 = q;                    // expected-error {{cannot bind to lvalue of type 'int *'}}
  P &&e2 = Object();             // expected-error {{no viable conversion from}}
  P &&e3 = +v;                   // expected-error {{could not bind to an rvalue of type 'volatile int *'}}
  const int **&&e4 = +qq;        // expected-error {{could not bind to an rvalue of type 'int **'}}
  static_cast<P &&>(static_cast<int *&&>(q)); // expected-error {{int *}}
}
} // namespace related
namespace arrays {
using X = int[3];
using F = int(int);
struct A {
  template <class T> operator T() const;
  operator X() const; // expected-error {{conversion function cannot convert to an array type}}
};
struct B {
  operator F() const; // expected-error {{conversion function cannot convert to a function type}}
};
template <class T> struct C {
  operator T() const; // expected-error {{array type}}
};
C<X> c;
struct Any {
  template <class T> operator T() const;
};
char f(const X &);
char f(F &);
long f(F *);
static_assert(sizeof(f(Any())) == 8);
void g(const X &);
void h() { g(Any()); } // expected-error {{no matching function for call to 'g'}}
} // namespace arrays
namespace deduced_targets {
template <class T> concept Any = true;
struct Distinct {
  operator auto() const { return 1; }
  operator auto *() const { return static_cast<int *>(nullptr); }
  operator const auto() const { return 2.0; }
  operator const auto &() const { return x; }
  operator decltype(auto)() const { return 'a'; }
  operator Any auto() const { return 3u; }
  operator Any decltype(auto)() const { return 4L; }
  int x = 0;
};
struct Duplicate {
  operator auto() const { return 1; }
  operator auto() const { return 2.0; } // expected-error {{conversion function cannot be redeclared}}
  operator Any auto() const { return 1; }
  operator Any auto() const { return 2; } // expected-error {{conversion function cannot be redeclared}}
};
int *use(const Distinct &d) { return d; }
struct TmplConv {
  template <class T> operator auto() const { return 1; } // expected-error {{'auto' not allowed in declaration of conversion function template}}
  template <class T> operator auto *() const { return (int *)0; } // expected-error {{'auto' not allowed in declaration of conversion function template}}
  template <class T> operator auto *&() const; // expected-error {{'auto' not allowed in declaration of conversion function template}}
  template <class T> operator decltype(auto)() const { return 1; } // expected-error {{'decltype(auto)' not allowed in declaration of conversion function template}}
  template <class T> operator Any auto() const { return 1; } // expected-error {{'auto' not allowed in declaration of conversion function template}}
  template <class T> operator auto T::*();
};
template <class T> struct OutOfLine {
  operator auto() const;
};
template <class T> OutOfLine<T>::operator auto() const { return T(); }
int use_out(OutOfLine<int> o) { return o; }
} // namespace deduced_targets

// A specialization names the type that is converted to.
namespace redefined {
template <class T> struct A { operator char(); operator T(); };
template <> A<int>::operator int() { return 1; }
template <> A<int>::operator int() { return 1; } // expected-error {{redefinition of 'operator int'}}
} // namespace redefined
namespace casts_to_references {
struct Number {
  operator int() const;
};
struct FromInt { FromInt(int); };
struct ExplicitFromInt { explicit ExplicitFromInt(int); };
struct ToFromInt { explicit operator FromInt() const; };
void f(Number n, ToFromInt t, int i) {
  (void)static_cast<FromInt &&>(n); // expected-error {{}}
  (void)static_cast<FromInt &&>(t);
  (void)static_cast<FromInt &&>(i);
  (void)static_cast<ExplicitFromInt &&>(i); // expected-error {{}}
  (void)(FromInt &&)t;
}
} // namespace casts_to_references
namespace sizes {
struct Several {
  operator int() const;
  operator long() const;
};
struct Any {
  template <class T> operator T() const;
};
void f(Several s, Any a) {
  new int[s]; // expected-error {{ambiguous}}
  new int[a];
}
} // namespace sizes
namespace explicit_in_conditions {
struct Explicit { explicit operator int() const; };
struct ExplicitBool { explicit operator bool() const; };
void f(Explicit e, ExplicitBool b) {
  if (e) {} // expected-error {{not contextually convertible to 'bool'}}
  (void)!e; // expected-error {{invalid argument type}}
  if (b) {}
  (void)(!b || b);
  (void)static_cast<bool>(e); // expected-error {{}}
}
} // namespace explicit_in_conditions
namespace constraints_of_conversions {
template <class T>
concept Small = sizeof(T) <= 2;
template <class T> struct Several {
  operator T() && requires Small<T>;
  operator int();
};
short f() { return Several<char>(); } // expected-error {{ambiguous}}
} // namespace constraints_of_conversions
namespace constructors_and_functions {
struct Any { template <class T> Any(T &&); };
struct Constant { template <class T> operator const T &() const; };
struct Value { template <class T> operator T(); };
void f(Any);
void g(const Any &);
void test(const Constant c, Value v) {
  f(c); // expected-error {{ambiguous}}
  g(v); // expected-error {{ambiguous}}
}
} // namespace constructors_and_functions
// Constraints do not count for functions of different classes that are not made from templates.
namespace constraints_of_two_classes {
template <class T> struct A { operator long &(); };
template <class T> struct B { operator long &() requires(sizeof(T) > 1); };
struct C : A<int>, B<int> {};
long &f(C c) { return c; } // expected-error {{ambiguous}}
} // namespace constraints_of_two_classes
namespace conditional {
struct B;
struct A {
  A(const B &);
};
struct B {
  operator A() const;
};
struct C {
  operator A() const;
};
A a(bool b, A x, B y, C z) {
  b ? x : z;
  return b ? x : y; // expected-error {{is ambiguous}}
}
} // namespace conditional
#include <initializer_list>
namespace lists {
struct A {
  A(std::initializer_list<A>);
};
struct B {
  B(A);
};
void f(A); // expected-note 0+ {{}}
void f(B); // expected-note 0+ {{}}
void g(A a) {
  f({a}); // expected-error {{call to 'f' is ambiguous}}
}
} // namespace lists
namespace results {
struct C {};
struct Value {
  operator const C();
};
struct Moves {
  operator const C &&();
  operator const int &&();
};
void f(Value v, Moves m) {
  const C &&r1 = v;
  const C &&r2 = m;
  C &&e1 = v;   // expected-error {{no viable conversion from}}
  C &&e2 = m;   // expected-error {{no viable conversion from}}
  int &&e3 = m; // expected-error {{no viable conversion from}}
}
} // namespace results

// The operands of ?: become pointers to one type with the qualifiers of both.
namespace common_pointers {
struct X { int i; };
struct Y : X {};
template <class T> struct To { operator T(); };
template <class A, class B> using Common = decltype(true ? To<A>() : To<B>());
template <class A, class B, class C> constexpr bool is_common = __is_same(Common<A, B>, C) && __is_same(Common<B, A>, C);
static_assert(is_common<const int *, volatile int *, const volatile int *>);
static_assert(is_common<const int *, volatile void *, const volatile void *>);
static_assert(is_common<const Y *, X *, const X *>);
static_assert(is_common<const int X::*, volatile int Y::*, const volatile int Y::*>);
static_assert(is_common<int *const *, const int **, const int *const *>);
template <class A, class B> concept HasCommon = requires { typename Common<A, B>; };
static_assert(!HasCommon<const int *, long *> && !HasCommon<int X::*, long X::*>);
const volatile int *f(bool c, volatile int *p) { return c ? To<const int *>() : p; }
} // namespace common_pointers

// a += {b} is a += T{b}.
namespace compound_lists {
struct S { explicit constexpr operator int() const { return 2; } };
constexpr int sum() { int i = 1; i += {2}, i <<= {S()}, i |= {}; return i; }
static_assert(sum() == 12);
template <class T> void add(T t) { t += {1}; }
void f(int i, int *p, double d) {
  add(i);
  i += {d}; // expected-error {{cannot be narrowed}}
  p += {1}; // expected-error {{of type 'int *' with an rvalue of type 'int'}}
}
} // namespace compound_lists

// Operators for pointers take two of the same type: `int *` and `char *` leave only the operators for numbers.
namespace pointers_and_numbers {
struct ToChar {
  operator int() const;
  operator char *() const;
};
struct ToInt {
  operator int() const;
  operator int *() const;
};
struct ToVoid {
  operator int() const;
  operator void *() const;
};
struct ToConst {
  operator const int *() const;
};
struct ToVolatile {
  operator volatile int *() const;
};
bool equal = ToChar() == ToInt(), less = ToChar() < ToInt();
decltype(ToChar() - ToInt()) difference = 1;
int &is_int = (difference);
bool ambiguous = ToVoid() == ToInt(); // expected-error {{use of overloaded operator '==' is ambiguous}}
bool more_qualified = ToConst() == ToVolatile();
long distance = ToConst() - ToVolatile();
} // namespace pointers_and_numbers

// A using-declaration does not name a conversion function that the class it looks into hides.
namespace using_hidden_conversion {
struct A {
  constexpr operator int() const { return 1; }
  constexpr operator long() const { return 1; }
};
struct B : A {
  constexpr operator int() const { return 2; }
  explicit constexpr operator long() const { return 2; }
  using A::operator int;
  using A::operator long;
};
struct C : B {
  using B::operator int;
};
struct D : B {
  using B::operator long;
};
static_assert(int(C()) == 2 && C().operator int() == 2);
static_assert(long(D()) == 2 && D().operator long() == 2);
} // namespace using_hidden_conversion

// `operator T` names functions and instances of templates, or those of the bases if the class has none for `T`.
namespace named_conversion_templates {
struct Base {
  constexpr operator char() const { return 1; }
};
struct ToPointer : Base {
  template <class T> constexpr operator T *() const { return nullptr; }
};
struct ToLarge : Base {
  template <class T> constexpr operator T() const requires(sizeof(T) > 1) { return 2; }
};
struct Both {
  constexpr operator char() const { return 3; }
  template <class T> constexpr operator T() { return 4; }
};
static_assert(ToPointer().operator char() == 1 && ToPointer().operator int *() == nullptr);
static_assert(ToLarge().operator char() == 1 && ToLarge().operator int() == 2);
static_assert(Both().operator char() == 4);
constexpr Both both;
static_assert(both.operator char() == 3);
char (Both::*address)() const = &Both::operator char;
} // namespace named_conversion_templates

// `nullptr_t` => `const void *` is a single conversion ([conv.ptr]/1), `int *` => `const void *` also adds a qualifier.
namespace null_or_pointer {
int object;
struct S {
  constexpr operator int *() const { return &object; }
  constexpr operator decltype(nullptr)() const { return nullptr; }
};
constexpr const void *to_void = S();
static_assert(to_void == nullptr);
constexpr const int *to_int = S();
static_assert(to_int == &object);
#ifdef LAMVIL_ONLY
// Without a qualifier no rule ranks them. clang takes the nullptr_t.
// CHECK: :[[#@LINE+1]]:{{.*}} error: conversion from 'null_or_pointer::S' to 'void *' is ambiguous
void *ambiguous = S();
struct Reversed {
  operator decltype(nullptr)() const;
  operator int *() const;
};
void take(void *);
// CHECK: :[[#@LINE+1]]:{{.*}} error: conversion from 'null_or_pointer::Reversed' to 'void *' is ambiguous
void test() { take(Reversed()); }
#endif
} // namespace null_or_pointer

// Constraints decide between member functions without a ref-qualifier and with "&", not with "&&".
namespace constraints_and_ref_qualifiers {
int object;
template <class T> struct Lvalue {
  constexpr operator int *() const { return nullptr; }
  constexpr operator char *() const & requires(sizeof(T) == 4) { return nullptr; }
};
template <class T> struct Rvalue {
  constexpr operator int *() const { return nullptr; }
  constexpr operator char *() const && requires(sizeof(T) == 4) { return nullptr; }
};
constexpr Lvalue<int> lvalue;
static_assert(!lvalue);
static_assert(!Lvalue<long>());
static_assert(!Rvalue<int>()); // expected-error {{ambiguous}}
} // namespace constraints_and_ref_qualifiers

// The type of an explicit conversion function becomes the target by at most a qualification conversion.
namespace types_of_explicit_conversions {
using Array = int[3];
struct Base {};
struct Derived : Base {};
template <class T> struct To {
  explicit operator T();
};
template <class T, class From> concept Constructible = requires(To<From> x) { static_cast<T>(x); };
static_assert(Constructible<int &, int &> && Constructible<const int &, int> && !Constructible<const long &, int>);
static_assert(Constructible<const int *, int *> && !Constructible<void *, int *>);
static_assert(Constructible<Array &, Array &> && !Constructible<int *, Array &> && !Constructible<int *&&, Array &>);
static_assert(Constructible<Derived &, Derived &> && !Constructible<Base &, Derived &> && !Constructible<Base, Derived>);
struct S : To<Array &> {
  template <class T> constexpr operator T() const { return T(); }
};
static_assert(static_cast<int *&&>(S()) == nullptr);
} // namespace types_of_explicit_conversions

// A list with one element initializes a scalar or a reference directly in T{x}, so explicit functions count.
namespace explicit_functions_in_lists {
struct Number {
  explicit operator int() const;
  operator double() const;
};
struct FromInt {
  explicit FromInt(int);
};
Number number;
int scalar{number};
const int &variable{number};
const FromInt &from_int{1};
struct Member {
  const int &reference;
  Member() : reference{number} {} // expected-error {{reference member 'reference' binds to a temporary object whose lifetime would be shorter than the lifetime of the constructed object}}
};
template <class T, class U> concept Braces = requires(U x) { T{x}; };
static_assert(Braces<const int &, Number> && Braces<int &&, Number> && !Braces<int &, Number>);
static_assert(Braces<const FromInt &, int> && !Braces<const long &, types_of_explicit_conversions::To<int>>);
const int &copied = {number}; // expected-error {{type 'double' cannot be narrowed to 'int' in initializer list}}
const FromInt &also_copied = {1}; // expected-error {{chosen constructor is explicit in copy-initialization}}
} // namespace explicit_functions_in_lists

// Of two pointer conversions to one type, the one that adds no qualifier is better.
namespace pointer_conversions_with_qualifiers {
struct Base {};
struct Derived : Base {};
template <class T, class U> struct Two {
  operator T() const;
  operator U() const = delete;
};
template <class To, class T, class U> concept First = requires(Two<T, U> x, void (*take)(To)) { take(x); };
static_assert(First<const void *, const char *, int *> && !First<const void *, int *, const char *>);
static_assert(First<const Base *, const Derived *, Derived *> && First<const Base *, decltype(nullptr), Derived *>);
static_assert(First<const int Derived::*, const int Base::*, int Base::*>);
static_assert(First<const volatile int Derived::*, const volatile int Derived::*, int Derived::*>);
static_assert(!First<const void *, const char *, const int *> && !First<const volatile void *, const char *, int *>);
} // namespace pointer_conversions_with_qualifiers

// [over.ics.ref]: constructors do not count for an argument that a reference can bind to by a conversion function.
namespace constructors_and_bindings {
struct FromAny {
  template <class T> FromAny(T &&);
};
struct ToBoth {
  operator FromAny &();
  operator FromAny() const;
};
struct ToLValue {
  operator FromAny &();
};
void take(FromAny &&);
void test(ToBoth both, ToLValue one) {
  take(both);
  take(static_cast<ToBoth &&>(both));
  take(one); // expected-error {{no matching function for call to 'take'}}
}
struct Base {};
struct Derived : Base {};
struct ToDerived {
  operator Base &();
  operator Derived();
};
int choose(Base &&);
char *choose(...);
char *text = choose(ToDerived());
Base &&initialized = ToDerived();
} // namespace constructors_and_bindings

// [class.member.lookup]: in a base, templates only count if no function has the type.
namespace templates_in_bases {
struct Base {
  template <class T> operator T();
  constexpr operator long() const { return 3; }
};
struct Derived : Base {};
static_assert(Derived().operator long() == 3);
static_assert(Derived().Base::operator long() == 3); // expected-error {{static assertion expression is not an integral constant expression}}
} // namespace templates_in_bases

// A using-declaration checks the access of the conversion functions to its type, not of the others.
namespace access_of_named_conversions {
struct A {
  operator long() const;

private:
  operator int() const;
  template <class T> operator T *() const;
};
struct B : A {
  using A::operator long;
};
long l = B();
template <class T> struct C : T {
  using T::operator long;
};
long m = C<A>();
struct D : A {
  using A::operator int; // expected-error {{'operator int' is a private member of 'access_of_named_conversions::A'}}
};
} // namespace access_of_named_conversions

// Constraints only tell apart conversion function templates to the same type.
namespace constrained_conversions {
template <class T> concept Small = sizeof(T) < 8;
struct A {
  template <class T> operator T() const;
  template <class T> operator const T &() const requires Small<T>;
};
struct B {
  template <class T> operator T() const;
  template <class T> operator T() const requires Small<T>;
};
struct C {
  template <class T> operator T() const;
  template <class T> operator const T *() const requires Small<T>;
};
void take(char);
void test(const A &a, const B &b, const C &c) {
  take(a); // expected-error {{to 'char' is ambiguous}}
  take(b);
  take(c);
  const int *p = c;
}
} // namespace constrained_conversions

// The constructor that copies the result of a conversion function takes no second conversion.
namespace copies_of_results {
struct Value {};
struct Width {
  Width(int);
};
struct Movable {
  Movable(Movable &);
  Movable(const Value &);
  operator Value() const;
};
struct Extended {
  Extended(const Extended &, Width = 1);
};
struct Source {
  operator const Movable &() const;
  operator const Extended &() const;
};
void take(Movable);
void extend(Extended);
void test(const Movable &m, Source s) {
  take(m);
  take(s); // expected-error {{constructor}}
  extend(s);
}
} // namespace copies_of_results

#ifdef LAMVIL_ONLY
// [dcl.init.ref]/5.4.1: if an rvalue reference can bind to no result, all functions compete for the temporary. g++ refuses
// both initializations, too. clang accepts them, as it leaves out the functions that return a reference.
namespace temporaries_of_rvalue_references {
struct Ambiguous {
  operator double &&() const;
  operator long() const;
};
struct LValue {
  operator double &() const;
  operator int() const;
};
void f(Ambiguous a, LValue l) {
  // CHECK: :[[@LINE+1]]:{{.*}} error: reference initialization of type 'int &&' {{.*}} is ambiguous
  int &&r = a;
  // The best function gives an lvalue of the type itself, which an rvalue reference does not bind to.
  // CHECK: :[[@LINE+1]]:{{.*}} error: no viable conversion from {{.*}} to 'double'
  double &&d = l;
}
} // namespace temporaries_of_rvalue_references
#endif

// A returned parameter is an xvalue only since C++23.
namespace returned {
struct T { operator int &&() &&; };
T &&same(T &&x) { return x; } // expected-error {{cannot bind to lvalue of type}}
int &&scalar(int &&x) { return x; } // expected-error {{rvalue reference to type 'int' cannot bind to lvalue of type 'int'}}
T &&moved(T &&x) { return static_cast<T &&>(x); }
} // namespace returned
