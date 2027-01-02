// RUN: %S/Inputs/verify.py %s -std=c++20
// Friends, defaulted members, default arguments, exception specifications and overriders
namespace overriding {
struct A {
  virtual void a();
  virtual void b() = delete;
  virtual ~A();
};
struct B : A {
  void a() = delete; // expected-error {{deleted function 'a' cannot override a non-deleted function}}
  void b(); // expected-error {{non-deleted function 'b' cannot override a deleted function}}
};
// Neither a defaulted function of a base nor an implicit one is exempt.
struct Defaulted {
  virtual ~Defaulted() = default;
};
struct Implicit : Defaulted {};
struct C : Defaulted {
  ~C() = delete; // expected-error {{deleted function '~C' cannot override a non-deleted function}}
};
struct C2 : virtual Implicit {
  ~C2() = delete; // expected-error {{deleted function '~C2' cannot override a non-deleted function}}
};
struct Undestroyed {
  ~Undestroyed() = delete;
};
struct DeletedByDefault {
  Undestroyed m;
  virtual ~DeletedByDefault() = default;
};
struct Also : DeletedByDefault {
  ~Also() = delete;
};
struct Not : DeletedByDefault {
  ~Not(); // expected-error {{non-deleted function '~Not' cannot override a deleted function}}
};
struct Static : A {
  static void a(); // expected-error {{'static' member function 'a' overrides a virtual function in a base class}}
  static void b(int);
};
template <class T> struct Parameter {
  virtual void a(T) const;
};
template <class T> struct StaticInTemplate : Parameter<T> {
  static void a(int); // expected-error {{'static' member function 'a' overrides a virtual function in a base class}}
};
template struct StaticInTemplate<long>;
template struct StaticInTemplate<int>; // expected-note 0-1 {{requested here}}
struct D1 {
  virtual ~D1();

private:
  friend struct DF;
};
template <class T> struct R {
  void f2()
    requires true;
};
struct R1 {
  virtual void f();
};
template <class T> struct R2 : R1 {
};
template struct R2<int>;
struct V {
  virtual void f();
  virtual void g();
};
struct V1 : virtual V {
  void f();
};
struct V2 : virtual V {
  void f();
};
struct V3 : V1, V2 {}; // expected-error {{virtual function 'overriding::V::f' has more than one final overrider in}}
struct V4 : V1, V2 {
  void f();
};
struct V5 : V1, virtual V {};
struct V6 : V3 {
  void f();
};
struct W1 : V {
  void f();
};
struct W2 : V {
  void f();
};
struct W3 : W1, W2 {};
struct T {
  template <class C> virtual void g(C); // expected-error {{'virtual' cannot be specified on member function templates}}
  template <class C> void h(C) = delete;
};
} // namespace overriding
namespace storage {
void f() {
  __thread int a; // expected-error {{'__thread' variables must have global storage}}
  thread_local int b;
  static __thread int c;
  _Thread_local int d; // expected-error {{'_Thread_local' variables must have global storage}}
}
} // namespace storage
namespace spaces {
namespace N1 {}
inline namespace N1 {} // expected-error {{non-inline namespace cannot be reopened as inline}}
inline namespace N2 {}
namespace N2 {}
namespace {}
inline namespace {} // expected-error {{non-inline namespace cannot be reopened as inline}}
} // namespace spaces
inline namespace std {} // expected-error {{cannot declare the namespace 'std' to be inline}}
namespace friends {
void f1();
struct X {
  void f2();
  static void f3();
};
namespace N {
template <class T> void f4(T);
}
struct Y {
  friend void ::friends::f1() {} // expected-error {{friend function definition cannot be qualified with}}
  friend void X::f2() {} // expected-error {{friend function definition cannot be qualified with 'X}}
  friend void friends::f1();
};
template <class T> void f5(T);
struct Z {
  friend void f5<int>(int) {} // expected-error {{friend function specialization cannot be defined}}
  friend void N::f4(int) {} // expected-error {{friend function definition cannot be qualified with 'N}}
};
void local() {
  void ok();
  struct L {
    friend void inner() {} // expected-error {{cannot define friend function in a local class definition}}
    friend void ok();
  };
}
template <class T> struct P {};
struct Q {
  template <class T> friend class P<T *>; // expected-error {{partial specialization cannot be declared as a friend}}
  template <class T> friend struct P;
};
struct G {
  friend int g1(bool = true); // expected-error {{friend declaration specifying a default argument must be a definition}}
  friend int g2(int = 0) { return 1; }
};
int g3(int);
struct H {
  friend int g3(int = 1); // expected-error {{friend declaration specifying a default argument must be the only declaration}}
};
} // namespace friends
namespace deleted {
void f();
void f() = delete; // expected-error {{deleted definition must be first declaration}}
template <class T> void g();
template <> void g<int>();
template <> void g<int>() = delete; // expected-error {{deleted definition must be first declaration}}
template <> void g<long>() = delete;
struct S {
  S();
};
S::S() = delete; // expected-error {{deleted definition must be first declaration}}
} // namespace deleted
namespace members {
struct I {
  static const int i = 0;
  static const int j = 0;
  static const int k;
  static constexpr int l = 1;
};
const int I::i = 0; // expected-error {{static data member 'i' already has an initializer}}
const int I::j(0); // expected-error {{static data member 'j' already has an initializer}}
const int I::k = 1;
const int I::l;
} // namespace members
namespace defaults {
void a(int (*f)(int x = 5)); // expected-error {{default arguments can only be specified for parameters in a function declaration}}
void (*b)(int = 17); // expected-error {{default arguments can only be specified for parameters in a function declaration}}
int (*c())(int = 22); // expected-error {{default arguments can only be specified for parameters in a function declaration}}
typedef void F(int = 1); // expected-error {{default arguments can only be specified for parameters in a function declaration}}
void d(int (&)(int = 2)); // expected-error {{default arguments can only be specified for parameters in a function declaration}}
using G = void(int = 3); // expected-error {{default arguments can only be specified for parameters in a function declaration}}
template <class... T> void e(T... t = 0); // expected-error {{parameter pack cannot have a default argument}}
auto l = [](void (*)(int = 4)) {}; // expected-error {{default arguments can only be specified for parameters in a function declaration}}
auto t(int) -> void (*)(int = 9); // expected-error {{default arguments can only be specified for parameters in a function declaration}}
struct X {
  void f(int (*)(int = 1) = nullptr); // expected-error {{default arguments can only be specified for parameters in a function declaration}}
};
} // namespace defaults
namespace defaulted {
struct A {
  A(const A &&) = default;
  A &operator=(const A &&) = default;
};
struct B {
  B(volatile B &&) = default;
  B &operator=(volatile B &&) = default;
};
struct C {
  C &&operator=(C &&) = default; // expected-error {{explicitly-defaulted move assignment operator must return}}
};
struct D {
  const D &operator=(D &&) = default; // expected-error {{explicitly-defaulted move assignment operator must return}}
};
struct E {
  E &operator=(E &&) const = default;
};
struct F {
  F(const volatile F &) = default;
  F &operator=(const volatile F &) = default;
};
struct G {
  G(G &);
  G &operator=(G &);
};
struct H {
  G g;
  H(const H &) = default;
  H &operator=(const H &) = default;
};
struct I {
  I &&operator=(const I &) = default; // expected-error {{explicitly-defaulted copy assignment operator must return}}
  I &operator=(const I &) const = default;
};
struct J {
  void operator=(const J &) = default; // expected-error {{explicitly-defaulted copy assignment operator must return}}
};
struct K {
  K(K &) = default;
  K &operator=(K) = default; // expected-error {{the parameter for an explicitly-defaulted copy assignment operator must be an lvalue reference type}}
  K(int = 0) = default; // expected-error {{an explicitly-defaulted default constructor cannot have default arguments}}
};
} // namespace defaulted
namespace specs {
extern void (*r1)() throw();
extern void (*r1)(); // expected-error {{redeclaration of 'r1' with a different type: 'void (*)()' vs 'void (*)()}}
extern void (*r2)() noexcept(true);
extern void (*r2)() noexcept(false); // expected-error {{redeclaration of 'r2' with a different type: 'void (*)()}}
template <bool X> void m1() noexcept(X);
template <bool X> void m1(); // expected-error {{'m1' is missing exception specification 'noexcept(X)}}
template <bool X, bool Y> void m2() noexcept(X);
template <bool X, bool Y> void m2() noexcept(Y); // expected-error {{exception specification in declaration does not match previous declaration}}
template <class T> struct C {
  ~C();
  void f() noexcept;
};
template <class T> struct C2 {
  ~C2();
};
} // namespace specs
namespace misc {
typedef int A;
typedef int &&RRef;
RRef &ar = 0; // expected-error {{non-const lvalue reference to type 'int' cannot bind to a temporary of type 'int}}
  int x;
extern inline int not_defined;
int use() { return not_defined; }
inline int defined = 1;
template <class T> struct X {
  void f1(int);
  template <class U> void f2(U);
};
template <> void X<int>::f1(int i = 17) {} // expected-error {{default argument not permitted on an explicit specialization of function 'f1}}
template <> template <class U> void X<int>::f2(U u = U()) {} // expected-error {{default arguments cannot be added to a function template that has already been declared}}
template <class T> using Id = T;
struct Id<int> *p; // expected-error {{alias template 'Id' cannot be referenced with the 'struct' specifier}}
template <class T> using X2 = X<T>;
struct X2<int> *q; // expected-error {{alias template 'X2' cannot be referenced with the 'struct' specifier}}
class Id<X<int>> *r; // expected-error {{alias template 'Id' cannot be referenced with the 'class' specifier}}
template <class T> typedef int TT; // expected-error {{a typedef cannot be a template}}
struct Y {
  int a, b;
  union {
    int c = 1;
    int d = 2; // expected-error {{initializing multiple members of union}}
  };
  union {
    int e;
    int f;
  } g = {1};
};
Y y = {1, 2, {.c = 1}};
} // namespace misc
namespace not_declared {
void a(int (*f)(int x = 5)); // expected-error {{default arguments can only be specified for parameters in a function declaration}}
void (*b)(int = 17); // expected-error {{default arguments can only be specified for parameters in a function declaration}}
int (*c())(int = 22); // expected-error {{default arguments can only be specified for parameters in a function declaration}}
typedef void F(int = 1); // expected-error {{default arguments can only be specified for parameters in a function declaration}}
void d(int (&)(int = 2)); // expected-error {{default arguments can only be specified for parameters in a function declaration}}
using G = void(int = 3); // expected-error {{default arguments can only be specified for parameters in a function declaration}}
struct X {
  void f(int (*)(int = 1) = nullptr); // expected-error {{default arguments can only be specified for parameters in a function declaration}}
};
struct Y {
  void (*f)(int = 1); // expected-error {{default arguments can only be specified for parameters in a function declaration}}
};
auto l = [](void (*)(int = 4)) {}; // expected-error {{default arguments can only be specified for parameters in a function declaration}}
auto t(int) -> void (*)(int = 9); // expected-error {{default arguments can only be specified for parameters in a function declaration}}
int(ok)(int = 1);
int *(ok2)(int = 1);
auto l2 = [](int = 4) {};
} // namespace not_declared
namespace redeclared {
extern int a;
extern long a; // expected-error {{redeclaration of 'a' with a different type: 'long' vs 'int}}
extern int b;
long b; // expected-error {{redefinition of 'b' with a different type: 'long' vs 'int}}
extern int c;
extern long c = 1; // expected-error {{redeclaration of 'c' with a different type: 'long' vs 'int}}
extern int e[];
extern int e[3];
extern long e[3]; // expected-error {{redeclaration of 'e' with a different type: 'long[3]' vs 'int[3]}}
extern void (*p)();
extern void (*p)();
typedef void F() noexcept;
extern F *q;
extern void (*q)() noexcept;
extern void f() noexcept;
void f() noexcept;
struct A {
  A(A &);
  A &operator=(A &);
};
struct B : A {
  B(const B &) = default;
  B &operator=(const B &) = default;
};
struct C {
  A a;
};
struct D {
  mutable A a;
  D(const D &) = default;
};
typedef int I;
extern I i;
extern int i;
extern const int j;
extern const I j;
extern void (*arr[])() noexcept;
extern void (*arr[2])() noexcept;
extern void (*arr[2])(); // expected-error {{redeclaration of 'arr' with a different type: 'void (*[2])()' vs 'void (*[2])() noexcept}}
} // namespace redeclared
namespace ref_qualifiers {
struct S {
  void f(int) &;
  void f(int) const; // expected-error {{cannot overload a member function with ref-qualifier '&' with a member function without a ref-qualifier}}
  void g(int) const;
  void g(int) &&; // expected-error {{cannot overload a member function without a ref-qualifier with a member function with ref-qualifier '&&'}}
  void h(int) &;
  void h(int) const &;
  void h(int) const &&;
  operator int() const;
  operator int() &; // expected-error {{cannot overload a member function without a ref-qualifier with a member function with ref-qualifier '&'}}
  operator long() &&;
  template <class T> void t(T) const &;
  template <class T> void t(T) const; // expected-error {{cannot overload a member function with ref-qualifier '&' with a member function without a ref-qualifier}}
  template <class T> void u(T) &;
  template <class T> void u(T) &&;
  template <class T> long u(T);
  template <class T> void u(T) requires(sizeof(T) > 1);
  template <int N> void u(int);
};
} // namespace ref_qualifiers

// [class.static.data]/3: a constexpr static data member can be declared again, any other inline one cannot.
namespace inline_members {
struct S {
  static inline int i;
  static inline const int j = 1;
  static constexpr int k = 1;
  static const int l = 1;
  static int m;
};
int S::i;              // expected-error {{redefinition of 'i'}}
inline const int S::j; // expected-error {{redefinition of 'j'}}
constexpr int S::k;
const int S::k;
const int S::l;
inline int S::m = 2;
template <class T> struct Tmpl {
  static inline T i;
  static T m;
  template <class U> static inline U u;
};
template <class T> T Tmpl<T>::i; // expected-error {{redefinition of 'i'}}
template <class T> T Tmpl<T>::m;
template <class T> T Tmpl<T>::m; // expected-error {{redefinition of 'm'}}
template <class T> template <class U> U Tmpl<T>::u; // expected-error {{redefinition of 'u'}}
template <> int Tmpl<int>::i = 2;
template <class T> struct Tmpl<T *> { static T m; };
template <class T> T Tmpl<T *>::m;
} // namespace inline_members

// [dcl.stc]/1: thread_local has to be in all declarations of a variable or in none.
namespace threads {
extern int a;
extern thread_local int a; // expected-error {{thread-local declaration of 'a' follows non-thread-local declaration}}
extern thread_local int b;
int b; // expected-error {{non-thread-local declaration of 'b' follows thread-local declaration}}
extern thread_local int c;
void inBlocks() {
  extern thread_local int c;
  extern int c; // expected-error {{non-thread-local declaration of 'c' follows thread-local declaration}}
  extern thread_local int d;
}
int d; // expected-error {{non-thread-local declaration of 'd' follows thread-local declaration}}
thread_local int c;
struct S {
  static thread_local int i, j;
};
int S::i; // expected-error {{non-thread-local declaration of 'i' follows thread-local declaration}}
thread_local int S::j;
template <class T> struct Tmpl {
  static thread_local T i;
  static T j;
};
template <> int Tmpl<int>::i;               // expected-error {{non-thread-local declaration of 'i' follows thread-local declaration}}
template <> thread_local long Tmpl<long>::i = 1;
template <> thread_local int Tmpl<int>::j;  // expected-error {{thread-local declaration of 'j' follows non-thread-local declaration}}
template <class T> thread_local T v;
template <> int v<int>;
} // namespace threads

// [dcl.fct.default]/4: a later declaration does not make a constructor a special member function.
namespace added_defaults {
struct A {
  A(int);
  A(A &, int);
  A(A &&, int);
  A(int, int, int);
  void f(int);
};
A::A(int = 0) {}        // expected-error {{addition of default argument on redeclaration makes this constructor a default constructor}}
A::A(A &, int = 0) {}   // expected-error {{addition of default argument on redeclaration makes this constructor a copy constructor}}
A::A(A &&, int = 0) {}  // expected-error {{addition of default argument on redeclaration makes this constructor a move constructor}}
A::A(int, int, int = 0) {}
void A::f(int = 0) {}
} // namespace added_defaults

// A placeholder needs an initializer also in a redeclaration.
namespace placeholders {
auto a = 0;
extern int a;
extern auto a; // expected-error {{with deduced type 'auto' requires an initializer}}
struct S {
  static const auto i = 1, j = 2;
};
const int S::i;
const auto S::j; // expected-error {{with deduced type 'const auto' requires an initializer}}
} // namespace placeholders

// A later declaration of a function template has no new default arguments, unlike one of a function.
namespace later_default_arguments {
template <class T> void f(T, int);
template <class T> void f(T, int = 0); // expected-error {{default arguments cannot be added to a function template}}
template <class T> void f(T, long = 0);
template <class T> void g(T, int = 0);
template <class T> void g(T, int);
void h(int);
void h(int = 0);
} // namespace later_default_arguments
