// C++26: classes with virtual bases in constant expressions. Each function gives at compile time what it gives at run
// time; clang 22 evaluates some of them differently.
// RUN: env CXXFLAGS=-std=c++26 %S/Inputs/compare.sh %s %t output
// RUN: not lamvil++ -fno-clang -std=c++23 -DOLD -fsyntax-only %s 2>&1 | FileCheck %s
extern "C" int printf(const char *, ...);
#ifdef OLD
struct V { int v = 1; }; struct A : virtual V {};
constexpr int f() { return A().v; }
// CHECK: error: static assertion expression is not an integral constant expression (construction of a class with virtual bases)
static_assert(f() == 1);
#else
#ifdef __lamvil__
#define CHECK(f, value) static_assert(f() == value)
#else
#define CHECK(f, value)
#endif

// The complete object constructs and destroys the virtual base, and a base calls its own functions.
struct Log {
  long long n = 0;
  constexpr void add(int i) { n = n * 10 + i; }
};
struct V {
  Log &log;
  int v;
  constexpr V(Log &log, int v) : log(log), v(v) {}
  constexpr virtual int f() const { return 1; }
  constexpr virtual ~V() { log.add(f()); }
};
struct A : virtual V {
  constexpr A(Log &log) : V(log, 5) { log.add(f()); }
  constexpr A(Log &log, int) : A(log) { log.add(v); }
  constexpr int f() const override { return 2; }
  constexpr ~A() { log.add(f()); }
};
struct B : virtual V {
  int b = 3;
  constexpr B(Log &log) : V(log, 6) { log.add(f()); }
  constexpr int f() const override { return b; }
  constexpr ~B() { log.add(f()); }
};
struct D : A, B {
  int d = 4;
  constexpr D(Log &log) : V(log, 7), A(log, 0), B(log) { log.add(f()); }
  constexpr int f() const override { return d; }
  constexpr ~D() { log.add(f()); }
};
constexpr long long order() {
  Log log;
  { D d(log); }
  { A a(log, 0); }
  return log.n;
}
CHECK(order, 273443212521);

// Within the constructor of a base, the virtual base is where the complete object has it.
struct P { constexpr virtual int f() const { return 1; } constexpr virtual int g() const { return 2; } };
struct Q : virtual P {
  int q = 3, called, casts;
  constexpr Q() {
    const P *p = this;
    called = p->f() * 10 + p->g();
    casts = (dynamic_cast<const Q *>(p) == this) * 10 + (dynamic_cast<const void *>(p) == this);
  }
  constexpr int f() const override { return q; }
};
struct R : virtual P { int r = 6; constexpr int g() const override { return r; } };
struct S : R, Q { int s = 5; };
constexpr long long inConstructor() {
  S s;
  const P &p = s;
  return s.called * 10000 + s.casts * 100 + p.f() * 10 + p.g();
}
CHECK(inConstructor, 321136);

// A covariant result, and a deleting destructor for a base.
struct C1 { int i = 1; constexpr virtual C1 *me() { return this; } constexpr virtual ~C1() {} };
struct C2 : virtual C1 { int j = 2; constexpr C2 *me() override { return this; } constexpr ~C2() {} };
struct C3 : virtual C2 { int k = 3; constexpr C3 *me() override { return this; } constexpr ~C3() {} };
constexpr long long covariant() {
  C1 *p = new C3;
  C2 *q = dynamic_cast<C2 *>(p);
  const int result = (p->me() == p) * 100 + q->me()->j * 10 + q->me()->i;
  delete p;
  return result;
}
CHECK(covariant, 121);

// [expr.dynamic.cast]/9.1: a public base of the only K, though K itself is a private base.
struct J { constexpr virtual int f() const { return 1; } };
struct K : virtual J {};
struct L : virtual J, private virtual K {};
constexpr long long casts() {
  L l;
  const J *j = &l;
  return (dynamic_cast<const K *>(j) != nullptr) * 10 + (dynamic_cast<const L *>(j) == &l);
}
CHECK(casts, 11);

// Copies, arrays, and a virtual base that two classes share.
struct W { int w[2] = {1, 2}; union { int i; char c; }; constexpr W() : c(3) {} };
struct X : virtual W { int x = 4; };
struct Y : X, virtual W { const int y = 5; };
constexpr long long copies() {
  Y a[2];
  a[1].w[1] = 7, a[1].i = 8;
  Y b = a[1];
  X x;
  x = b;
  return x.w[1] * 1000 + x.i * 100 + a[0].w[1] * 10 + b.y;
}
CHECK(copies, 7825);

// Objects with static storage.
struct M { mutable int m = 1; int n = 2; virtual int f() const { return n; } };
struct N : virtual M { int o = 3; };
struct O { N a, b; };
constexpr O object;
static_assert(object.b.n == 2 && object.b.o == 3);

int main() {
  // Through pointers, so that the calls run.
  long long (*volatile functions[])() = {order, inConstructor, covariant, casts, copies};
  for (auto f : functions)
    printf("%lld\n", f());
  object.b.m = 9;
  const M &m = object.b;
  printf("%d %d %d\n", object.a.m, m.m, m.f());
}
#endif
