// Using-declarations, and what a class cannot have.
// RUN: %S/Inputs/verify.py %s -std=c++20
namespace N {
int a;
void f(int);
struct S {};
template <class T> void t(T);
enum E { e1 };
enum class F { f1 };
namespace M {
int m;
}
template <class T>
concept C = true;
} // namespace N
namespace N2 {
int a;
void f(int);
struct S {};
} // namespace N2
struct B {
  int b;
  void g();
  void g(int);
  typedef int T;
  static int s;
  enum { be };

protected:
  int p;

private:
  int q;
  void h();
};
struct B2 {
  int b2;
};
struct D : B {
  using B::b;
  using B::be;
  using B::g;
  using B::h; // expected-error {{'h' is a private member of 'B}}
  using B::nope; // expected-error {{no member named 'nope' in 'B}}
  using B::p;
  using B::q; // expected-error {{'q' is a private member of 'B}}
  using B::T;
  using B2::b2; // expected-error {{using declaration refers into 'B2', which is not a base class of 'D}}
  void g(int);
  using B::B;
  int B2;
};
using B::b; // expected-error {{using declaration cannot refer to class member}}
using B::s; // expected-error {{using declaration cannot refer to class member}}
struct Z {
  using N::a; // expected-error {{using declaration in class refers into 'N', which is not a class}}
  using N::S; // expected-error {{using declaration in class refers into 'N', which is not a class}}
};
using N::M; // expected-error {{using declaration cannot refer to a namespace}}
using N::nope; // expected-error {{no member named 'nope' in namespace 'N}}
using N::t<int>; // expected-error {{using declaration cannot refer to a template specialization}}
using N::a;
using N::f;
using N::S;
using N2::a; // expected-error {{target of using declaration conflicts with declaration already in scope}}
using N2::f;
using N2::S; // expected-error {{target of using declaration conflicts with declaration already in scope}}
void f(int); // expected-error {{declaration conflicts with target of using declaration already in scope}}
void user() {
  f(1); // expected-error {{call to 'f' is ambiguous}}
  a = 1;
  S s;
  using N::a;
  int a; // expected-error {{declaration conflicts with target of using declaration already in scope}}
  {
    using N::a;
  }
}
using namespace N;
using namespace Nope; // expected-error {{expected namespace name}}
namespace A1 = N;
namespace A1 = N2; // expected-error {{redefinition of 'A1' as an alias for a different namespace}}
namespace N = N2; // expected-error {{redefinition of 'N}}
namespace A2 = Nope; // expected-error {{expected namespace name}}
namespace A3 = N::S; // expected-error {{expected namespace name}}
void user2() {
  using N::f;
  void f(int); // expected-error {{declaration conflicts with target of using declaration already in scope}}
  {
    void f(int);
    using N2::f; // expected-error {{target of using declaration conflicts with declaration already in scope}}
  }
}
int f(int); // expected-error {{functions that differ only in their return type cannot be overloaded}}
typedef int I1;
typedef long I1; // expected-error {{typedef redefinition with different types ('long' vs 'int')}}
typedef int I1;
using I1 = int;
using I1 = char; // expected-error {{type alias redefinition with different types ('char' vs 'int')}}
struct K {
  typedef int X;
  typedef int X; // expected-error {{redefinition of 'X}}
  int X2;
  void X2(); // expected-error {{redefinition of 'X2' as different kind of symbol}}
  void X3();
  int X3; // expected-error {{duplicate member 'X3}}
  struct X4 {};
  struct X4 {}; // expected-error {{redefinition of 'X4}}
  int X4;
  using X5 = int;
  using X5 = int; // expected-error {{redefinition of 'X5}}
};
struct K2 {
  int a;
  int a; // expected-error {{duplicate member 'a}}
  void f(int);
  int f(int); // expected-error {{functions that differ only in their return type cannot be overloaded}}
  void f(int) const;
  void g();
  void h(int);
  void h(const int); // expected-error {{class member cannot be redeclared}}
};
struct K3 {
  K3();
  int K3; // expected-error {{member 'K3' has the same name as its class}}
};
struct K4 {
  typedef int K4; // expected-error {{member 'K4' has the same name as its class}}
};
struct K5 {
  void K5(); // expected-error {{constructor cannot have a return type}}
};
struct K6 {
  static int K6; // expected-error {{member 'K6' has the same name as its class}}
};
struct K7 {
  enum { K7 }; // expected-error {{member 'K7' has the same name as its class}}
};
struct Q {
  friend int fr; // expected-error {{friends can only be classes or functions}}
  friend struct Q2;
  friend void ff();
  friend void ff2() {}
  friend void Q::gg(); // expected-error {{friend declaration of 'gg' does not match any declaration in 'Q}}
  friend int;
  friend N::S;
  virtual friend void v(); // expected-error {{'virtual' is invalid in friend declarations}}
  static friend void w(); // expected-error {{'static' is invalid in friend declarations}}
};
struct W {
  mutable const int a; // expected-error {{'mutable' and 'const' cannot be mixed}}
  mutable int &b; // expected-error {{'mutable' cannot be applied to references}}
  mutable static int c; // expected-error {{cannot combine with previous 'mutable' declaration specifier}}
  int d : 40;
  int e : 0; // expected-error {{named bit-field 'e' has zero width}}
  int : -1; // expected-error {{anonymous bit-field has negative width (-1)}}
  int g : 3 = 2;
  void *h : 3; // expected-error {{bit-field 'h' has non-integral type 'void *}}
  static int i : 2; // expected-error {{static member 'i' cannot be a bit-field}}
  float j : 2; // expected-error {{bit-field 'j' has non-integral type 'float}}
  int k : 1.5; // expected-error {{integral constant expression must have integral or unscoped enumeration type, not 'double}}
  virtual int l; // expected-error {{'virtual' can only appear on non-static member functions}}
  explicit int m; // expected-error {{'explicit' can only appear on non-static member functions}}
  inline int n; // expected-error {{'inline' can only appear on functions and non-local variables}}
  typedef int o : 3; // expected-error {{typedef member 'o' cannot be a bit-field}}
  auto q2 = 1; // expected-error {{'auto' not allowed in non-static struct member}}
  static const auto t = 1;
  register int u; // expected-error {{storage class specified for a member declaration}}
  extern int v; // expected-error {{storage class specified for a member declaration}}
  thread_local int w; // expected-error {{'thread_local' is only allowed on variable declarations}}
  constexpr int x = 1; // expected-error {{non-static data member cannot be constexpr; did you intend to make it static?}}
  static const float z = 1.0; // expected-error {{in-class initializer for static data member of type 'const float' requires 'constexpr' specifier}}
  static int zz = 1; // expected-error {{non-const static data member must be initialized out of line}}
};
struct Y {
  virtual void f() = 1; // expected-error {{initializer on function does not look like a pure-specifier}}
  void g() = 0; // expected-error {{'g' is not virtual and cannot be declared pure}}
  virtual void h() override; // expected-error {{'h' marked 'override' but does not override any member functions}}
  void i() final; // expected-error {{only virtual member functions can be marked 'final}}
  static virtual void j(); // expected-error {{'virtual' can only appear on non-static member functions}}
  virtual Y(); // expected-error {{constructor cannot be declared 'virtual}}
  virtual ~Y() const; // expected-error {{'const' qualifier is not allowed on a destructor}}
  ~Y(int); // expected-error {{destructor cannot have any parameters}}
  int ~Y(); // expected-error {{destructor cannot have a return type}}
  Y() const; // expected-error {{'const' qualifier is not allowed on a constructor}}
  friend Y(); // expected-error {{must use a qualified name when declaring a constructor as a friend}}
  operator int(int); // expected-error {{conversion function cannot have any parameters}}
  int operator int(); // expected-error {{conversion function cannot have a return type}}
  static operator long(); // expected-error {{conversion function must be a non-static member function}}
  operator void();
  template <class T> virtual void k(T); // expected-error {{'virtual' cannot be specified on member function templates}}
  void l() volatile &;
  void m() &;
  void m(); // expected-error {{cannot overload a member function with ref-qualifier '&' with a member function without a ref-qualifier}}
};
struct FF final {};
struct GG : FF {}; // expected-error {{base 'FF' is marked 'final}}
struct HH {
  virtual void f() final;
  virtual void g();
};
struct II : HH {
  void f(); // expected-error {{declaration of 'f' overrides a 'final' function}}
  void g() override;
  void h() override; // expected-error {{only virtual member functions can be marked 'override}}
  void g(int) override; // expected-error {{only virtual member functions can be marked 'override}}
};
struct JJ : JJ {}; // expected-error {{base class has incomplete type}}
struct Inc;
struct KK : Inc {}; // expected-error {{base class has incomplete type}}
struct MM : B, B {}; // expected-error {{base class 'B' specified more than once as a direct base class}}
struct NN : virtual B, B {}; // expected-error {{base class 'B' specified more than once as a direct base class}}
union UU : B {}; // expected-error {{unions cannot have base classes}}
struct OO : UU {}; // expected-error {{unions cannot be base classes}}
enum EE : float {}; // expected-error {{non-integral type 'float' is an invalid underlying type}}
enum EE2 : B {}; // expected-error {{non-integral type 'B' is an invalid underlying type}}
struct PP : N::F {}; // expected-error {{base specifier must name a class}}
union U1 {
  int &r; // expected-error {{union member 'r' has reference type 'int &}}
  static int s;
  virtual void f(); // expected-error {{unions cannot have virtual functions}}
  struct {
    int x;
  };
  B b;
};
struct An {
  struct {
    int a;
    void f(); // expected-error {{functions cannot be declared in an anonymous struct}}
  };
  union {
    int c;
    int c; // expected-error {{duplicate member 'c}}
    int b;
  };
  struct {
  private:
    int z; // expected-error {{anonymous struct cannot contain a private data member}}
  };
};
struct RR {
  virtual int f();
  virtual B *g();
  virtual B &h();
  virtual void i() const;
};
struct SS : RR {
  void f(); // expected-error {{virtual function 'f' has a different return type ('void') than the function it overrides (which has return type 'int')}}
  D *g();
  B2 &h(); // expected-error {{return type of virtual function 'h' is not covariant with the return type of the function it overrides ('B2 &' is not derived from 'B &')}}
  int i();
};
struct TT {
  TT(TT); // expected-error {{copy constructor must pass its first argument by reference}}
  TT(int, int = 3);
  template <class T> TT(T);
  TT &operator=(TT, int); // expected-error {{overloaded 'operator=' must be a binary operator (has 3 parameters)}}
  void operator()(int = 3);
  int operator[](int, int); // expected-error {{overloaded 'operator[]' cannot have more than one parameter before C++23}}
  void operator,(); // expected-error {{overloaded 'operator,' must be a binary operator (has 1 parameter)}}
  void operator&&(int, int); // expected-error {{overloaded 'operator&&' must be a binary operator (has 3 parameters)}}
  TT *operator->(int); // expected-error {{overloaded 'operator->' must be a unary operator (has 2 parameters)}}
  static int operator+(TT, TT); // expected-error {{overloaded 'operator+' cannot be a static member function}}
};
struct VV {
  static void sf() const; // expected-error {{static member function cannot have 'const' qualifier}}
  static void sg() { this; } // expected-error {{invalid use of 'this' outside of a non-static member function}}
  int def(int x = y); // expected-error {{invalid use of non-static data member 'y}}
  int def2(int x, int = x); // expected-error {{default argument references parameter 'x}}
  int y;
  int def3(int = sizeof(y));
  static int z;
  int def4(int = z);
  int arr[]; // expected-error {{flexible array member 'arr' with type 'int[]' is not at the end of struct}}
  int arr2[0];
  int after;
  int fa[];
};

namespace members_and_bases {
struct A {
  int i;
};
struct B : virtual virtual A {}; // expected-error {{duplicate 'virtual' in base specifier}}
} // namespace members_and_bases
