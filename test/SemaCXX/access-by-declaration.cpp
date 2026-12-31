// RUN: %S/Inputs/verify.py %s -std=c++20
// Whose declaration it is decides which types it can name.
class A {
  typedef int I;
  I f();
  friend I g(I);
  static I x;
  template <int> struct Q;
  template <int> friend struct R;
  template <class T> friend I tf(T, I);

protected:
  struct B {};
  typedef long L;
};
A::I A::f() { return 0; }
A::I g(A::I p);
A::I g(A::I p) {
  A::I q = p;
  return q;
}
A::I A::x = 0;
template <A::I> struct A::Q {};
template <A::I> struct R {};
template <A::I> struct S {}; // expected-error {{'I' is a private member of 'A}}
template <class T> A::I tf(T, A::I) {
  A::I k = 0;
  return k;
}
template <class T> A::I tg(T); // expected-error {{'I' is a private member of 'A}}
struct D : A {
  L l;
  I i; // expected-error {{'I' is a private member of 'A}}
};
struct E : A::B {}; // expected-error {{'B' is a protected member of 'A}}
class F {
  A::I m; // expected-error {{'I' is a private member of 'A}}
};
struct P0 {};
struct P1 : private P0 {
  using Pub = int;
  P0 *ok;
};
struct P2 : P1 {
  P0 *bad; // expected-error {{'P0' is a private member of 'P0}}
  ::P0 *good;
  Pub p;
  void f(P0); // expected-error {{'P0' is a private member of 'P0}}
};
struct P3 : private P1 {};
struct P4 : P3 {
  Pub p; // expected-error {{'Pub' is a private member of 'P1}}
  P3::Pub q; // expected-error {{'Pub' is a private member of 'P1}}
};
struct P5 : private P1 {
  using P1::Pub;
};
struct P6 : P5 {
  Pub p;
};
P5::Pub p5;
class N {
  struct In {
    struct Deep {};
    typedef int T;
    In *q;
    N *n;
  };

public:
  typedef In Out;
  struct Pub {
    In i;
  };
  static In make();
};
N::Out no;
N::Out::T nt;
N::Out::Deep nd;
N::In::T ni; // expected-error {{'In' is a private member of 'N}}
decltype(N::make())::T nm;
N::Pub np;
template <class T> struct Ex {};
template <> struct Ex<A::I> {};
template struct Ex<N::In>;
template <class T> void ef(T) {}
template <> void ef<N::In>(N::In) {}
template void ef(A::B);
template <class T> int sf(typename T::I *);
template <class T> long sf(...);
static_assert(sizeof(sf<A>(0)) == sizeof(long));
void lo() {
  N::In x; // expected-error {{'In' is a private member of 'N}}
  auto l = [](N::In) {}; // expected-error {{'In' is a private member of 'N}}
  (void)static_cast<N::In *>(nullptr); // expected-error {{'In' is a private member of 'N}}
  new N::In; // expected-error {{'In' is a private member of 'N}}
  try {
  } catch (N::In) { // expected-error {{'In' is a private member of 'N}}
  }
  for (N::In *p = 0; p;); // expected-error {{'In' is a private member of 'N}}
}
enum EN : N::In::T { en1 }; // expected-error {{'In' is a private member of 'N}}
int arr[sizeof(N::In)]; // expected-error {{'In' is a private member of 'N}}
N::In (*fp)(); // expected-error {{'In' is a private member of 'N}}
int N::*pm;
void (*fq)(N::In); // expected-error {{'In' is a private member of 'N}}
N::In ar2[3], ar3; // expected-error {{'In' is a private member of 'N}}
typedef N::In *Tp1, *Tp2; // expected-error {{'In' is a private member of 'N}}
namespace ns {
N::In nn; // expected-error {{'In' is a private member of 'N}}
using X = N::In; // expected-error {{'In' is a private member of 'N}}
} // namespace ns
extern N::In ex1; // expected-error {{'In' is a private member of 'N}}
struct Fr {
  friend struct N::In; // expected-error {{'In' is a private member of 'N}}
  friend class A::B; // expected-error {{'B' is a protected member of 'A}}
};
class V {
  template <class T> struct TT {};
  template <class T> using TA = T;
  enum class Sc { a };

public:
  template <class T> struct TP {};
};
V::TT<int> v1; // expected-error {{'TT' is a private member of 'V}}
V::TA<int> v2; // expected-error {{'TA' is a private member of 'V}}
V::Sc v3; // expected-error {{'Sc' is a private member of 'V}}
int v4 = (int)V::Sc::a; // expected-error {{'Sc' is a private member of 'V}}
V::TP<int> v5;
template <template <class> class> struct TTP {};
TTP<V::TT> v6; // expected-error {{'TT' is a private member of 'V}}
namespace through_bases {
struct M {
  int a;
  static int b;
  enum { c };
};
class P : M {};
struct N : P {
  int f() { return a; } // expected-error {{'a' is a private member of 'through_bases::M}}
  int g() { return b; } // expected-error {{'b' is a private member of 'through_bases::M}}
  int h() { return c; } // expected-error {{'c' is a private member of 'through_bases::M}}
};
struct O : protected M {
  struct In {
    int f() { return b + c; }
  };
};
struct Q : O {
  int f() { return a + b + c; }
};
enum class E { v, w };
struct R {
  enum { e };
  int m;
};
class S : R {
  using E::v;
  using enum E;
  int x = int(v) + int(w);

public:
  using R::e;
};
E y = S::v; // expected-error {{'v' is a private member of 'through_bases::S}}
E z = S::w; // expected-error {{'w' is a private member of 'through_bases::S}}
int u = S::e;
} // namespace through_bases
class Again {
public:
  enum A : int;
  enum class B;
  struct C;
  template <class> struct D;
  enum F : int;

private:
  enum A : int {}; // expected-error {{'A' redeclared with 'private' access}}
  enum class B {}; // expected-error {{'B' redeclared with 'private' access}}
  struct C {}; // expected-error {{'C' redeclared with 'private' access}}
  template <class> struct D {}; // expected-error {{'D' redeclared with 'private' access}}
  friend struct C;
  struct C *p;

public:
  enum F : int {};
};
