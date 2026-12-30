// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
// Bases without virtual functions: layout, lookup, conversions, order.
struct A {
  int a;
  char c;
  A() : a(1), c('a') { printf("A()\n"); }
  A(int x) : a(x), c('x') { printf("A(%d)\n", x); }
  ~A() { printf("~A %d\n", a); }
  int get() const { return a; }
  void set(int v) { a = v; }
};
struct B {
  long b;
  B() : b(2) { printf("B()\n"); }
  ~B() { printf("~B\n"); }
  int get() const { return 20; }
};
struct E {};
struct C : A, private B, E {
  char d;
  int c;
  C() : A(7), d('d'), c(3) { printf("C() %d %ld\n", a, b); }
  ~C() { printf("~C\n"); }
  using A::get;
  int both() { return A::get() + B::get(); }
  long bb() const { return b; }
};
struct D : C {
  short s;
  D() {
    s = 4;
    set(9);
  }
  D(const D &) = default;
  D &operator=(const D &) = default;
};
struct P {
  int x;
  char y;
};
struct Q : P {
  char z;
}; // POD base: no reuse
struct R {
  int x;
  char y;
  R() {}
};
struct S : R {
  char z;
}; // reuse
struct E2 : E {
  E e;
  int i;
};
struct E3 : E, E2 {};
struct Bits {
  int a : 3;
  int b : 5;
  Bits() {}
};
struct Bits2 : Bits {
  char c;
  int d : 4;
};
struct Al {
  alignas(16) char c;
  Al() {}
};
struct Al2 : Al {
  char d;
  int e;
};
int f(const A &a) { return a.get(); }
int g(A *p) { return p ? p->a : -1; }
int h(A a) { return a.a; }
int over(A *) { return 1; }
int over(void *) { return 2; }
int over(C *) { return 3; }
B *up(C *c);
struct Conv {
  operator int() const { return 5; }
  operator const char *() const { return "conv"; }
};
struct Conv2 : Conv {
  operator int() const { return 6; }
};
int main() {
  printf("%zu %zu %zu %zu %zu %zu %zu %zu %zu %zu\n", sizeof(C), sizeof(D), sizeof(Q), sizeof(S), sizeof(E2),
         sizeof(E3), sizeof(Bits2), sizeof(Al2), alignof(Al2), sizeof(E));
  printf("%zu %zu %zu\n", __builtin_offsetof(S, z), __builtin_offsetof(E2, i), __builtin_offsetof(Bits2, c));
  D d;
  D d2 = d;
  d2 = d;
  printf("%d %d %d %d\n", f(d), g(&d), g((D *)0), h(d));
  A *pa = &d;
  C *pc = static_cast<C *>(pa);
  D *pd = (D *)pa;
  printf("%d %d %d\n", pc == &d, pd == &d, pa == pc);
  printf("%d %d %d\n", over(&d), over(pa), over((int *)0));
  printf("%d %ld %d\n", d.both(), d.bb(), d.C::A::get());
  const A &r = C();
  printf("%d\n", r.a);
  A sliced = d;
  sliced.a = 77;
  d.A::operator=(sliced);
  printf("%d\n", d.a);
  Conv2 cv;
  int i = cv;
  const char *s = cv;
  printf("%d %s\n", i, s);
  A *cond = i ? &d : pa;
  const A &cr = i == 6 ? d : *pa;
  printf("%d %d\n", cond == pa, &cr == pa);
  C arr[2];
  printf("%d\n", arr[1].a);
}
