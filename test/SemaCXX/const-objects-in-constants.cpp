// RUN: %S/Inputs/verify.py %s -std=c++20
// Constant expressions do not change const objects, but their initialization and destruction do.
namespace std { using size_t = decltype(sizeof(0)); template <class T, class... A> constexpr T *construct_at(T *p, A &&...a) { return ::new ((void *)p) T((A &&)a...); } template <class T> constexpr void destroy_at(T *p) { p->~T(); } }
constexpr void *operator new(std::size_t, void *p) noexcept { return p; }
struct N { int v; constexpr N(int x) : v(x) { set(5); } constexpr void set(int x) { v = x; } };
constexpr int a(bool writes = true) { const int c = 1; const int *p = &c; if (writes) const_cast<int &>(c) = 2; return *p; }
static_assert(a()); // expected-error {{not an integral constant expression}}
struct S { const int m = 1; int n = 1; mutable int u = 1; };
constexpr int c1(bool writes = true) { S s; if (writes) const_cast<int &>(s.m) = 2; return s.m; }
static_assert(c1()); // expected-error {{not an integral constant expression}}
constexpr int c2(bool writes = true) { const S s; if (writes) const_cast<int &>(s.n) = 2; return s.n; }
static_assert(c2()); // expected-error {{not an integral constant expression}}
constexpr int c4(bool writes = true) { const int x[2] = {1, 2}; if (writes) const_cast<int &>(x[1]) = 2; return x[1]; }
static_assert(c4()); // expected-error {{not an integral constant expression}}
constexpr int c5(bool writes = true) { S s; if (writes) std::construct_at(const_cast<int *>(&s.m), 3); return s.m; }
static_assert(c5()); // expected-error {{not an integral constant expression}}
constexpr int c6(bool writes = true) { const int *p = new const int(1); if (writes) const_cast<int &>(*p) = 2; int r = *p; delete p; return r; }
static_assert(c6()); // expected-error {{not an integral constant expression}}
constexpr int c7(const int x) { const_cast<int &>(x) = 2; return x; }
static_assert(c7(1)); // expected-error {{not an integral constant expression}}
constexpr int d6(bool writes = true) { using C = const N; const N &r = C(1); if (writes) const_cast<N &>(r).v = 7; return r.v; }
static_assert(d6() == 7); // expected-error {{not an integral constant expression}}
struct Bad { const int m; constexpr Bad() : m(1) { const_cast<int &>(m) = 2; } };
constexpr Bad bad; // expected-error {{must be initialized by a constant expression}}

// Valid.
constexpr int c3() { const S s; s.u = 2; return s.u; } static_assert(c3() == 2);
constexpr int c8() { S s; std::destroy_at(&s); std::construct_at(&s); return s.m; } static_assert(c8() == 1);
constexpr int d1() { int c = 1; const int &r = c; const_cast<int &>(r) = 2; return c; } static_assert(d1() == 2);
struct K { int m; constexpr K() : m(1) { m = 2; } constexpr ~K() { m = 3; } }; constexpr int d2() { const K s; return s.m; }
static_assert(d2() == 2);
struct M { const K k; int z; constexpr M() : z(k.m) {} }; constexpr int d3() { const M s; return s.k.m + s.z; }
static_assert(d3() == 4);
constexpr const K global; static_assert(global.m == 2);
constexpr int d4() { const N n[2] = {1, 2}; return n[1].v; } static_assert(d4() == 5);
struct A { K k; int j = 1; }; struct D : K {}; struct B { const A a; }; struct E { const K k[2]; }; struct V : K { int z; constexpr V() : z(1) { z = 2; m = 4; } };
constexpr int e1() { const A a{}; return a.k.m; } static_assert(e1() == 2);
constexpr int e2() { const D d{}; return d.m; } static_assert(e2() == 2);
constexpr int e3() { B b{}; const B c{}; return b.a.k.m + c.a.k.m; } static_assert(e3() == 4);
constexpr int e4() { const E e{}; const A x[2]{}; return e.k[1].m + x[1].k.m; } static_assert(e4() == 4);
constexpr int e5() { const V v; return v.m + v.z; } static_assert(e5() == 6);
constexpr int e6() { const D *d = new const D{}; const A *a = new const A[2]{}; int r = d->m + a[1].k.m; delete d; delete[] a; return r; }
static_assert(e6() == 4);
struct Bits { const int a : 3 = 1; int b : 4 = 2; mutable int c : 5 = 3; int d = 4; };
constexpr int e7() { Bits b; b.b = 5; b.d = 6; b.c++; const Bits c; c.c = 7; return b.b + b.d + b.c + c.c; }
static_assert(e7() == 22);
constexpr const A g{}; static_assert(g.k.m == 2); constexpr const A h[2]{}; static_assert(h[1].k.m == 2);
constexpr int e8() { const int x = 1; int s = 0; const int a[] = {1, 2, 3}; for (const int i : a) s += i; auto f = [x, s]() mutable { s++; return s + x; }; f(); return f(); }
static_assert(e8() == 9);
constexpr int by(const A a) { return a.k.m; } static_assert(by(A{}) == 2);
struct U { union { const int a; int b; }; constexpr U() : a(1) { b = 2; } }; static_assert(U().b == 2);
struct Self { int i; int a = [this] { this->i = 5; return 6; }(); }; struct Outer { const Self s = {}; };
constexpr Self s1 = {}, s2[2] = {}; static_assert(s1.i + s2[1].i == 10); constexpr Outer s3 = {}; static_assert(s3.s.i == 5);
constexpr int f1() { const Self s = {}; Outer o{}; using C = const Self; return s.i + o.s.i + C{}.i; } static_assert(f1() == 15);
constexpr int f2() { const Self *p = new const Self{}; int r = p->i; delete p; return r; } static_assert(f2() == 5);
constexpr int f3(const Self s) { return s.i; } static_assert(f3({}) == 5);
constexpr int f4() { Outer o{}; std::construct_at(&o); return o.s.i; } static_assert(f4() == 5);

// What a lambda captures is a constant only if the variable is one.
struct Captured {
  int i;
  constexpr int get() const { return i; }
  void method() const {
    [this] { constexpr int m = get(); }; // expected-error {{must be initialized by a constant expression}}
  }
};
void captures(int n, const Captured &p) {
  Captured a = {n};
  [&] { constexpr int m = a.get(); };               // expected-error {{must be initialized by a constant expression}}
  [&] { constexpr int m = p.get(); };               // expected-error {{must be initialized by a constant expression}}
  [b = Captured{1}] { constexpr int m = b.get(); }; // expected-error {{must be initialized by a constant expression}}
}

// Like a short std::string: the destructor compares a pointer into the object.
struct PointsInside {
  char *p;
  char buffer[4] = {};
  constexpr PointsInside() : p(buffer) {}
  constexpr ~PointsInside() {
    if (p != buffer)
      delete p;
  }
};
constexpr PointsInside points_inside;

// Literals that cannot share their bytes have different addresses.
constexpr const char *abc = "abc", *abd = "abd", *bc = "bc", *ab = "ab";
static_assert(abc != abd && abc != bc && abc != ab && abc + 1 != abd + 1 && abc + 3 != bc);
static_assert(abc + 3 != ab + 2);
static_assert(abc + 1 != bc); // expected-error {{not an integral constant expression}}
static_assert(abc + 3 != ""); // expected-error {{not an integral constant expression}}
static_assert(L"a" != L"b");
