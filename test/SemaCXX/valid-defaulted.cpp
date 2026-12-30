// RUN: %S/Inputs/verify.py %s -std=c++20
// Exception specifications of defaulted functions. expected-no-diagnostics
namespace first {
struct A {
  A();
  A(const A &) noexcept(false) = default;
  A &operator=(const A &) noexcept(false) = default;
  ~A() noexcept(false) = default;
};
static_assert(!__is_nothrow_assignable(A &, const A &));
static_assert(!noexcept(A(*(const A *)0)));
static_assert(__is_trivially_assignable(A &, const A &));
struct B {
  B() noexcept(false) = default;
  B(B &&) noexcept(true) = default;
  B &operator=(B &&);
};
static_assert(!noexcept(B()));
B &B::operator=(B &&) = default;
static_assert(!__is_nothrow_assignable(B &, B &&));
struct C {
  ~C() noexcept(false) {}
};
struct D {
  C c;
  ~D() noexcept = default;
  D() noexcept = default;
};
static_assert(noexcept(((D *)0)->~D()));
static_assert(!noexcept(((A *)0)->~A()));
struct E1 {
  B b;
};
static_assert(!noexcept(E1()));
struct F {
  A a;
  F &operator=(const F &) = default;
};
static_assert(!__is_nothrow_assignable(F &, const F &));
static_assert(noexcept(sizeof(A(*(const A *)0))));
void take(A) noexcept;
A &ar();
static_assert(!noexcept(take(ar())));
static_assert(!noexcept(ar() = ar()));
static_assert(!__is_nothrow_constructible(A, const A &));
static_assert(!__is_nothrow_constructible(B));
struct G {
  G() noexcept(false) = default;
  int x;
};
static_assert(!noexcept(G()));
static_assert(!noexcept(G{}));
A copy(const A &a) { return a; }
} // namespace first
namespace later {
struct B {
  B(B &&) noexcept(true) = default;
  B &operator=(B &&);
  B();
};
B &B::operator=(B &&) = default;
B::B() = default;
B &b();
static_assert(!noexcept(b() = static_cast<B &&>(b())));
static_assert(!noexcept(B()));
static_assert(!__is_trivially_assignable(B &, B &&));
template <class T> struct C {
  C();
  C(const C &);
  C &operator=(const C &);
  ~C();
  T t;
};
template <class T> C<T>::C() = default;
template <class T> C<T>::C(const C &) = default;
template <class T> C<T> &C<T>::operator=(const C &) = default;
template <class T> C<T>::~C() = default;
static_assert(!noexcept(C<int>()));
static_assert(!__is_trivially_copyable(C<int>));
static_assert(!__is_trivially_constructible(C<int>));
static_assert(noexcept(((C<int> *)0)->~C()));
static_assert(!__is_nothrow_assignable(C<int> &, const C<int> &));
C<int> make(const C<int> &c) {
  C<int> d = c;
  d = c;
  return d;
}
struct D {
  D();
  D(const D &);
  ~D();
  int x;
  bool operator==(const D &) const;
};
D::D() = default;
D::D(const D &) = default;
D::~D() = default;
bool D::operator==(const D &) const = default;
static_assert(!noexcept(D()));
static_assert(!__is_trivially_copyable(D));
D make2(const D &c) {
  D d = c;
  return d;
}
} // namespace later

// What a class can do follows from its parts, also if nothing has looked at its implicit members: can it be copied,
// moved, assigned a copy and moved to, are these trivial, and does it have a default constructor?
namespace parts {
#define CHECK(T, c, m, ca, ma, tc, tm, tca, tma, d) \
  static_assert(__is_constructible(T, const T &) == c && __is_constructible(T, T &&) == m); \
  static_assert(__is_assignable(T &, const T &) == ca && __is_assignable(T &, T &&) == ma); \
  static_assert(__is_trivially_constructible(T, const T &) == tc && __is_trivially_constructible(T, T &&) == tm); \
  static_assert(__is_trivially_assignable(T &, const T &) == tca && __is_trivially_assignable(T &, T &&) == tma); \
  static_assert(__is_constructible(T) == d)
struct Plain { int i; };
CHECK(Plain, 1, 1, 1, 1, 1, 1, 1, 1, 1);
struct Own { Own(int); int i; };
CHECK(Own, 1, 1, 1, 1, 1, 1, 1, 1, 0);
struct Virtual { Virtual(int); virtual void f(); };
CHECK(Virtual, 1, 1, 1, 1, 0, 0, 0, 0, 0);
static_assert(noexcept(Virtual(static_cast<Virtual &&>(*(Virtual *)0))));
struct Derived : Virtual { Derived(); Plain p; };
CHECK(Derived, 1, 1, 1, 1, 0, 0, 0, 0, 1);
struct Holds { Holds(); Derived d[2]; const Own c; };
CHECK(Holds, 1, 1, 0, 0, 0, 0, 0, 0, 1);
struct Ref { int &r; };
CHECK(Ref, 1, 1, 0, 0, 1, 1, 0, 0, 0);
struct RRef { int &&r; };
CHECK(RRef, 0, 1, 0, 0, 0, 1, 0, 0, 0);
struct Dtor { ~Dtor(); };
CHECK(Dtor, 1, 1, 1, 1, 0, 0, 1, 1, 1);
struct HoldsDtor { Dtor d; };
CHECK(HoldsDtor, 1, 1, 1, 1, 0, 0, 1, 1, 1);
class Private { ~Private(); };
struct HoldsPrivate { Private p; };
CHECK(HoldsPrivate, 0, 0, 1, 1, 0, 0, 1, 1, 0);
template <class T> concept CanNew = requires(const T &t) { new T(t); };
static_assert(CanNew<Plain> && !CanNew<HoldsPrivate>);
class Protected { protected: ~Protected(); };
struct HasBase : Protected { HasBase(); };
CHECK(HasBase, 1, 1, 1, 1, 0, 0, 1, 1, 1);
struct MoveOnly { MoveOnly(MoveOnly &&); };
struct HoldsMove { MoveOnly m; int i; };
CHECK(HoldsMove, 0, 1, 0, 0, 0, 0, 0, 0, 0);
struct NonConst { NonConst(NonConst &); };
struct HoldsNonConst { NonConst n; };
CHECK(HoldsNonConst, 0, 0, 1, 1, 0, 0, 1, 1, 0);
struct Tmpl { template <class T> Tmpl(T &&); };
struct HoldsTmpl { HoldsTmpl(); Tmpl t; };
CHECK(HoldsTmpl, 1, 1, 1, 1, 1, 1, 1, 1, 1);
struct TmplAssign { template <class T> TmplAssign &operator=(T &&); };
struct HoldsAssign { TmplAssign t; };
CHECK(HoldsAssign, 1, 1, 1, 1, 1, 1, 1, 1, 1);
union U { int i; Plain p; };
CHECK(U, 1, 1, 1, 1, 1, 1, 1, 1, 1);
union UVirtual { UVirtual(); ~UVirtual(); int i; Virtual v; };
CHECK(UVirtual, 0, 0, 0, 0, 0, 0, 0, 0, 1);
struct Vol { volatile Plain p; };
CHECK(Vol, 0, 0, 0, 0, 0, 0, 0, 0, 1);
struct VolInt { volatile int i; };
CHECK(VolInt, 1, 1, 1, 1, 1, 1, 1, 1, 1);
struct Mut { Mut(int); mutable Virtual v; mutable Plain p; };
CHECK(Mut, 1, 1, 1, 1, 0, 0, 0, 0, 0);
struct VBase : virtual Plain { };
CHECK(VBase, 1, 1, 1, 1, 0, 0, 0, 0, 1);
struct Init { int i = 3; const int j = 4; };
CHECK(Init, 1, 1, 0, 0, 1, 1, 0, 0, 1);
struct Abstract { Abstract(); virtual void f() = 0; };
struct Concrete : Abstract { void f(); };
CHECK(Concrete, 1, 1, 1, 1, 0, 0, 0, 0, 1);
struct VAssign { VAssign(int); virtual VAssign &operator=(const VAssign &); };
struct D2 : VAssign { using VAssign::VAssign; };
CHECK(D2, 1, 1, 1, 1, 0, 0, 0, 0, 0);
struct Lit { constexpr Lit(int i) : i(i) {} int i; Plain p{}; };
constexpr Lit l1{2};
constexpr Lit l2 = l1;
static_assert(l2.i == 2);
struct LitV { constexpr LitV(int i) : i(i) {} int i; virtual void f() const {} };
constexpr LitV v1{3};
constexpr LitV v2 = v1;
static_assert(v2.i == 3);
struct Eq { int a; Virtual *v; bool operator==(const Eq &) const = default; };
static_assert(Eq{1, 0} == Eq{1, 0});
} // namespace parts
