// Memory, moves, implicit members and classes in functions, against clang.
// RUN: %S/Inputs/compare.sh %s %t
// RUN: env CXXFLAGS="-std=c++11 -fsized-deallocation" %S/Inputs/compare.sh %s %t
// RUN: env CXXFLAGS="-std=c++17 -fno-sized-deallocation" %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
struct T { static int live; int id; T() : id(++live) { printf("T%d\n", id); } T(int i) : id(i) { ++live; } ~T() { printf("~T%d\n", id); --live; } };
int T::live;
struct P { int a, b; };
struct Own { static int news; int v; Own(int v) : v(v) {} void *operator new(unsigned long n) { ++news; return ::operator new(n); } void operator delete(void *p) { --news; ::operator delete(p); } };
int Own::news = 0;
struct Mv { int *p; Mv() : p(new int(3)) {} Mv(Mv &&o) : p(o.p) { o.p = nullptr; printf("move\n"); } Mv(const Mv &o) : p(new int(*o.p)) { printf("copy\n"); } ~Mv() { delete p; } Mv &operator=(Mv &&o) { int *t = p; p = o.p; o.p = t; printf("move=\n"); return *this; } };
Mv mk() { Mv m; return m; }
struct Arr { T t[2]; int k = 4; };
template <class X> struct Unused {};
struct Outer { struct Inner { int f() { return 42 + K; } }; enum { K = 3 }; Inner in; typedef int I; I g() { Inner i; return i.f() + in.f(); } mutable int mu = 1; void bump() const { ++mu; } };
#ifdef __cpp_sized_deallocation
long sized_deallocation = __cpp_sized_deallocation;
#endif
int main() {
  T *t = new T; T *u = new T[3]; int n = 2; T *w = new T[n];
  printf("live %d\n", T::live);
  delete t; delete[] u; delete[] w;
  int *i = new int(5), *j = new int[10](), *z = new int[n]; P *p = new P{1, 2}; P *q = new P();
  printf("%d %d %d %d %d\n", *i, j[9], p->b, q->a, T::live);
  delete i; delete[] j; delete[] z; delete p; delete q;
  Own *o = new Own(3); printf("%d %d\n", o->v, Own::news); delete o; printf("%d\n", Own::news);
  Mv a = mk(); Mv b = a; Mv c = static_cast<Mv &&>(a); b = mk();
  printf("%d %d\n", *b.p, *c.p);
  { Arr x; Arr y = x; printf("%d\n", y.k); y = x; }
  Outer out; printf("%d\n", out.g()); const Outer &co = out; co.bump(); printf("%d\n", co.mu);
  char buf[sizeof(T)]; 
  struct Local { int v; Local(int x) : v(x) {} int sq() const { return v * v; } } l(7);
  { struct Local { int v = 9; int sq() const { return v; } } l2; printf("%d\n", l2.sq()); }
  printf("%d\n", l.sq());
  bool f = n > 1; T k(50); int r = (f ? T(60) : T(70)).id; printf("%d\n", r);
  if (f && T(80).id) printf("and\n");
  const T &rr = f ? k : T(90); printf("%d\n", rr.id);
}
