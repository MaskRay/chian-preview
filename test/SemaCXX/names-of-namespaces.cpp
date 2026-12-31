// RUN: %S/Inputs/verify.py %s -std=c++20
// Names that several namespaces have, and other declarations of a name.
namespace a {
typedef int T;
struct S {};
typedef S U;
enum E { e1 };
template <class> struct C;
template <class X> using Al = X *;
int v;
void f();
namespace n {}
extern "C" int c;
struct tag {};
} // namespace a
namespace b {
typedef int T;
using a::S;
typedef a::S U;
using a::C;
using a::E;
using a::e1;
using a::v;
template <class X> using Al = X *;
int f;
namespace m = a::n;
namespace n {}
extern "C" int c;
int tag;
} // namespace b
namespace both {
using namespace a;
using namespace b;
T t;
S s;
U u;
E e = e1;
C<int> *c;
int *p = &v;
struct tag x;
int f; // The names of new declarations are not looked up.
void n();
struct Al;
int g() { return f; }
} // namespace both
namespace directives {
using namespace a;
using namespace b;
int g() { return f; } // expected-error {{reference to 'f' is ambiguous}}
Al<int> al;           // expected-error {{reference to 'Al' is ambiguous}}
using namespace n;    // expected-error {{reference to 'n' is ambiguous}}
} // namespace directives

struct A1 {};
typedef int A1; // expected-error {{redefinition}}
typedef int A2;
struct A2 {}; // expected-error {{definition of type 'A2' conflicts with typedef of the same name}}
struct A3 {};
typedef A3 A3;
struct M {
  struct B1 {};
  typedef int B1; // expected-error {{redefinition}}
  struct B2 {};
  typedef B2 B2;
  template <class> struct M {}; // expected-error {{member 'M' has the same name as its class}}
};
extern int x1;
extern int x2[];
int y1(int);
void block() {
  extern char x1; // expected-error {{redeclaration of 'x1' with a different type: 'char' vs 'int'}}
  extern int x2[4];
  char y1(int); // expected-error {{functions that differ only in their return type cannot be overloaded}}
  char y1(char);
}

template <class> struct F {
  friend void defined() {} // expected-error {{redefinition of 'defined'}}
  friend int declared();
};
F<int> f1;
F<char> f2;
void declared(); // expected-error {{functions that differ only in their return type cannot be overloaded}}
void later();
template <class> struct G1 {
  friend int later(); // expected-error {{functions that differ only in their return type cannot be overloaded}}
};
G1<int> g1;
template <int N> struct G2 {
  friend int same(char) requires(N == 1) { return 1; }
  friend int same(char) requires(N == 2) { return 2; }
};
G2<1> g21;
G2<2> g22;
template <class, class = void> struct G3 {
  static const bool value = false;
};
template <class T> struct G3<T, typename T::type> {
  static const bool value = true;
};
class G4 {
  friend struct G3<G4>;
  typedef void type;
};
static_assert(G3<G4>::value, "");

struct D1 {
  typedef int type;
  int i;
  void f();
};
struct D2 {
  typedef int type;
  int i;
  void f(int);
};
struct D3 {
  typedef long type;
};
template <class... T> struct G : T... {
  using typename T::type...; // expected-error {{target of using declaration conflicts with declaration already in scope}}
};
template struct G<D1, D2>;
template struct G<D1, D3>;
template <class T, class U> struct H : T, U {
  using T::f;
  using U::f;
  using T::i;
  using U::i; // expected-error {{target of using declaration conflicts with declaration already in scope}}
};
template struct H<D1, D2>;
template <class T> struct I {
  typedef typename T::type type; // expected-error {{type 'int' cannot be used prior to '::' because it has no members}}
};
template struct I<int>;

inline namespace j::k {} // expected-error {{nested namespace definition cannot be 'inline'}}
namespace [[deprecated]] j::l {} // expected-error {{attributes cannot be specified on a nested namespace definition}}

// A block declares functions and extern variables of the namespace around it.
namespace blocks {
namespace N {}
namespace alias = N;
int var;
void function();
typedef int Type;
struct Tag {};
enum { enumerator };
template <class T> void many(T);
template <class T> struct Class;
template <class T> concept Concept = true;
namespace other {
int used;
}
using other::used;
void f() {
  int N();          // expected-error {{redefinition of 'N' as different kind of symbol}}
  extern int N;     // expected-error {{redefinition of 'N' as different kind of symbol}}
  int var();        // expected-error {{redefinition of 'var' as different kind of symbol}}
  extern int function; // expected-error {{redefinition of 'function' as different kind of symbol}}
  int Concept();    // expected-error {{redefinition of 'Concept' as different kind of symbol}}
  extern int many;  // expected-error {{redefinition of 'many' as different kind of symbol}}
  int Class();      // expected-error {{redefinition of 'Class' as different kind of symbol}}
}
void g() {
  int alias(), Type(), Tag(), enumerator(), many(), used();
  extern int var;
  void function();
}
void h(int N) {
  int function;
  static int Class;
}
namespace inner {
int N();
void f() { int N(), var(); }
} // namespace inner
} // namespace blocks

namespace friends {
template <class T> void known(T);
struct A {
  friend void known<>(int);
  friend void unknown<int>(int); // expected-error {{no function template matches function template specialization 'unknown'}}
};
template <class T> void unknown(T);
template <class T> struct B;
template <class T> void later(B<T>);
template <class T> struct B {
  friend void later<>(B);
  friend void missing<>(B); // expected-error {{no candidate function template was found for dependent friend function template specialization}}
};
struct C {
  template <int> struct D;
  template <int> struct E;
};
struct C::D {}; // expected-error {{redefinition of 'D' as different kind of symbol}}
template <int> struct C::E {};
} // namespace friends

// What a using-declaration names is in several scopes.
namespace sets {
namespace s { void f(int); inline namespace a { void f(int, int); template <class T> void f(T *); } }
namespace n { using s::f; void f(); void g() { f(); f(1); f(1, 2); f(""); } }
namespace before { void f(); using s::f; }
namespace templates { using s::f; template <class T> void f(T); }
namespace same { using s::f; void f(int, int); } // expected-error {{declaration conflicts with target of using declaration already in scope}}
namespace same_before { void f(int); using s::f; } // expected-error {{target of using declaration conflicts with declaration already in scope}}
}
