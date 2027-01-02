// What is read behind an error.
// RUN: %S/Inputs/verify.py %s -std=c++20
template <class T> concept C = true;
struct S {
  int a, b;
};
// The member of the local class is checked when the function around it has failed.
void f() {
  static auto [m, k] = S();
  struct R {
    int f() { return m; }
  };
  int i;
  i.x; // expected-error {{member reference base type 'int' is not a structure or union}}
}
void g() {
  C decltype(1) a = 1;      // expected-error {{expected 'auto' or 'decltype(auto)' after concept name}}
  C<> decltype(1 + 1) b = 1; // expected-error {{expected 'auto' or 'decltype(auto)' after concept name}}
  C decltype(auto) c = 1;
}
C decltype(1) d = 1; // expected-error {{expected 'auto' or 'decltype(auto)' after concept name}}
C decltype(1) h();   // expected-error {{expected 'auto' or 'decltype(auto)' after concept name}}
template <class T> void i() {
  C decltype(T()) a = 1; // expected-error {{expected 'auto' or 'decltype(auto)' after concept name}}
}
// A constructor with an error is found in its class, though it is none of the members.
namespace constructors {
struct B {
  B() : a(1) ), b(2), a(3) {} // expected-error {{expected '{'}}
};
struct N : B {};
N n;
struct D {
  D(int) : a(1) ), b(2) {} // expected-error {{expected '{'}}
};
struct E : D {
  using D::D;
} e(1);
template <class T> struct X {
  X(const X &);
};
template <class T> X<T>::X(const char *&other) {} // expected-error {{does not match any declaration in 'constructors::X<T>'}}
X<int> f(X<int> x) { return x; }
struct Y {
  Y(const Y &);
};
Y::Y(const char *&other) {} // expected-error {{out-of-line definition of 'Y' does not match any declaration in 'constructors::Y'}}
Y f(Y y) { return y; }
} // namespace constructors
// Friends without a type.
struct F {
  friend; // expected-error {{a type specifier is required for all declarations}}
  int n;
};
template <class T> struct G {
  friend [[]]; // expected-error {{a type specifier is required for all declarations}}
};
G<int> g_of_int;
// Definitions in the underlying type of an enumeration.
enum class E1 : int
enum class E1 : int { a1 }; // expected-error {{'E1' cannot be defined in a type specifier}}
enum class E2 : struct S2 {}; // expected-error {{'S2' cannot be defined in a type specifier}}
struct WithBitFields {
  enum E3 : int { a3 } b : 3;
  E3 c : 2;
  enum : unsigned { d };
};
// A requires clause without a function.
struct R {
  m1 requires true; // expected-error 1+ {{}}
};
// Members of what the builtin templates make.
template <class T, T... I> struct Sequence {
  static const int size = sizeof...(I);
  using type = T;
};
__make_integer_seq<Sequence, int, 3>::nothing n1; // expected-error {{no type named 'nothing' in 'Sequence<int, 0, 1, 2>'}}
int n2 = __make_integer_seq<Sequence, int, 3>::m; // expected-error {{no member named 'm' in 'Sequence<int, 0, 1, 2>'}}
__type_pack_element<1, int, Sequence<int>>::nothing n3; // expected-error {{no type named 'nothing' in 'Sequence<int>'}}
__make_integer_seq<Sequence, int, 3>::type n4 = __make_integer_seq<Sequence, int, 3>::size;
// Other templates in the place of one of a class.
namespace others {
template <class T> int variable;    // expected-note 0+{{}}
template <class T> void function(); // expected-note 0+{{}}
template <class T> using alias = T; // expected-note 0+{{}}
template <class T> concept concepts = true; // expected-note 0+{{}}
} // namespace others
template <class T> struct others::variable {}; // expected-error {{redefinition of 'variable' as different kind of symbol}}
template <class T> struct others::function {}; // expected-error {{redefinition of 'function' as different kind of symbol}}
template <class T> struct others::alias {};    // expected-error {{redefinition of 'alias' as different kind of symbol}}
template <class T> struct others::concepts {}; // expected-error {{redefinition of 'concepts' as different kind of symbol}}
// Without the ";" the next declaration was looked at as a part of this one.
namespace semicolons {
template <int N> struct A {};
A<3> a1 A<4> a2; // expected-error {{expected ';'}}
struct B {} A<5> a3; // expected-error {{expected ';' after struct}}
A<4> *p2 = &a2;
A<5> *p3 = &a3;
} // namespace semicolons
// The enumerators of an enumeration that is only tried.
void tries_enum() {
  int enum class E3 { a, b }; // expected-error {{cannot combine with previous 'int' declaration specifier}}
}
// Nested arguments are read several times, which an error in them must not make exponential.
namespace nested {
template <int N> struct V { static constexpr int v = N; };
// An error that ends a reading, and one behind which it goes on.
int a = V<V<V<V<V<V<V<V<V<V<V<V<V<V<V<V<V<V<V<V<V<V<V<V<nope>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v; // expected-error {{use of undeclared identifier 'nope'}}
int b = V<V<V<V<V<V<V<V<V<V<V<V<V<V<V<V<V<V<V<V<V<V<V<V<V<1, 2>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v; // expected-error {{too many template arguments}}
// Nor are valid casts in the parameters of other casts.
#define CAST(type, x) (type(decltype(x)))0
#define CASTS(x) CAST(int (*), CAST(int (*const), CAST(int (V<1>::*), CAST(int (*(*)(int)), x))))
static_assert(sizeof(CASTS(CASTS(CASTS(CASTS(CASTS(CASTS(0))))))) == sizeof(void *));
} // namespace nested
// A declaration of a system header that waits is outlined, which skips brackets: those behind __attribute__ and catch
// need not be there, and one that is not closed ends behind the declaration. Nothing reads these, so the error behind
// them makes the exit status certain.
// RUN: printf '# 1 "s.h" 1 3\nstruct S { int f() __attribute__; };\ntemplate <class T> void g() try {} catch ;\n# 1 "m.cpp" 2\nint y = nope;\n' > %t.cpp
// RUN: not lamvil++ -fno-clang -fsyntax-only %t.cpp 2>/dev/null
// RUN: printf '# 1 "t.h" 1 3\n  T&operator{(;Z\n' > %t.open.cpp
// RUN: not lamvil++ -fno-clang -fsyntax-only %t.open.cpp 2>/dev/null
// The variable that holds the members of an anonymous struct, which is invalid at namespace scope, has no name.
namespace anonymous_member {
static struct { float held; }; // expected-error {{anonymous}}
void redeclares() { extern int held; } // expected-error {{of 'held'}}
} // namespace anonymous_member
// A member whose class is looked up while its parameters are read, before it has a type.
// RUN: printf 'template<T> struct V\n  struct:A{h2(V::' > %t.outline.cpp && not lamvil++ -fno-clang -fsyntax-only -ferror-limit=0 %t.outline.cpp 2>/dev/null
// A base that names a template without arguments is left out, with the name that it would pass on.
namespace bare_base {
template <class W> struct A {};
struct I : A { // expected-error {{expected class name}}
  A::value v; // expected-error {{'A}}
  unsigned long f() { return sizeof(v); }
};
} // namespace bare_base
// A template without arguments is no dependent type that could be before "::".
namespace bare_qualifier {
template <class T> struct A {};
template <class T> struct B : A<T> {};
typename B::type c = 1; // expected-error {{use of class template 'B' requires template arguments}}
int printf(const char *, ...);
void f() { printf("", c); }
} // namespace bare_qualifier
// A conversion function whose type has an error has no signature to compare.
// RUN: printf 'struct s { operator enum E(); };\nvoid f() { s().operator int(); }\n' > %t.conversion.cpp && not lamvil++ -fno-clang -fsyntax-only -ferror-limit=0 %t.conversion.cpp 2>/dev/null
// An unnamed class behind "template<>" in a system header has no name to look up.
// RUN: printf '# 1 "s.h" 1 3\nenum E {}; template<> class {};\n' > %t.unnamed.cpp && not lamvil++ -fno-clang -fsyntax-only %t.unnamed.cpp 2>/dev/null
// Nor with a named parameter in what fails, whose number made every read of the names around it a new one.
// RUN: printf 'template <int> struct V { V<V<V<V<V<V<V<V<V<V<V<V<V<V<V<V (char *p' > %t.nested.cpp && not lamvil++ -fno-clang -fsyntax-only %t.nested.cpp 2>/dev/null
// The symbol of an ambiguous name is new, in the arena of the trial that reads it, and the cached name points to it.
// RUN: printf 'namespace { int twice; }\nint twice;\nvoid f() { g<twice>(1); }\n' > %t.ambiguous.cpp && not lamvil++ -fno-clang -fsyntax-only %t.ambiguous.cpp 2>/dev/null
// A using-declaration that names a namespace has no members that could be reopened.
// RUN: printf 'namespace N { namespace M { using N::M; namespace M {} } }\n' > %t.used.cpp && not lamvil++ -fno-clang -fsyntax-only -ferror-limit=0 %t.used.cpp 2>/dev/null
// The template that a qualified class name finds can be that of a function.
// RUN: printf 'struct O { void operator+(auto) { class O::operator+; } };\n' > %t.operator.cpp && not lamvil++ -fno-clang -fsyntax-only -ferror-limit=0 -std=c++20 %t.operator.cpp 2>/dev/null
// A typedef without a type is not compared with the member of another base that has its name.
// RUN: printf 'struct A { typedef T; };\nstruct B { typedef T; };\nstruct C : A, B { T t; };\n' > %t.untyped.cpp && not lamvil++ -fno-clang -fsyntax-only -ferror-limit=0 %t.untyped.cpp 2>/dev/null
// A friend template that is truncated finds its class, which is no template.
// RUN: printf 'struct A{template<>friend void A()' > %t.friend.cpp && not lamvil++ -fno-clang -fsyntax-only -ferror-limit=0 %t.friend.cpp 2>/dev/null
// A concept with an error is a template without a pattern, which a class behind it looks up in a system header.
// RUN: printf '# 1 "s.h" 1 3\ntemplate<>concept Any=Any}struct Any{};\n' > %t.concept.cpp && not lamvil++ -fno-clang -fsyntax-only -std=c++20 -ferror-limit=0 %t.concept.cpp 2>/dev/null
// A typedef with the name of a conversion function is no conversion function.
// RUN: printf 'struct N { typedef int operator bool; };\nvoid f(N n) { if (n) {} }\n' > %t.typedef.cpp && not lamvil++ -fno-clang -fsyntax-only -ferror-limit=0 %t.typedef.cpp 2>/dev/null
// A variable array of an incomplete type has no size to multiply an index with.
// RUN: printf 'struct Loud;\nvoid f(int m) { Loud a[][m]; a[1]; }\n' > %t.vla.cpp && not lamvil++ -fno-clang -fsyntax-only -ferror-limit=0 %t.vla.cpp 2>/dev/null
// A constraint that finds the function which it constrains cannot be answered.
// RUN: printf 'struct A {};\ntemplate<class T> bool operator<(T a, T b) requires requires { a < b; };\nbool x = A() < A();\n' > %t.recursive.cpp && not lamvil++ -fno-clang -fsyntax-only -std=c++20 %t.recursive.cpp 2>&1 | grep -q "depends on itself"
// Each of two virtual functions of a class with the same signature keeps a slot of the table.
// RUN: printf 'template <class> struct S { virtual void f() {} virtual void f() {}\n  template <void (S::*M)()> static void g(S *p) { (p->*M)(); } };\nvoid h(S<int> *p) { S<int>::g<&S<int>::f>(p); }\n' > %t.slots.cpp && not lamvil++ -fno-clang -ferror-limit=0 -c -o %t.slots.o %t.slots.cpp 2>/dev/null

// The default argument of a parameter list that is not closed ends at the end of the file.
// RUN: printf 'template <class T> int f(T::x = 1;\nint main() { f(); }\n' > %t.unclosed.cpp && not lamvil++ -fno-clang -fsyntax-only %t.unclosed.cpp 2>/dev/null
