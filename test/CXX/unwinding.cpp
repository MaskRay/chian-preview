// Objects end when a function of another file throws, at each point where one can,
// and in the right order.
// RUN: clang++ -w -DTHROWS -c %s -o %t.main.o
// RUN: clang++ -w -c %s -o %t.ref.o && clang++ %t.main.o %t.ref.o -o %t.ref && %t.ref > %t.expected
// RUN: lamvil -w -fno-clang -verify -c %s -o %t.O0.o && clang++ %t.main.o %t.O0.o -o %t.O0 && %t.O0 | diff %t.expected -
// RUN: lamvil -w -fno-clang -verify -O2 -c %s -o %t.O2.o && clang++ %t.main.o %t.O2.o -o %t.O2 && %t.O2 | diff %t.expected -
#ifdef THROWS
#include <cstdio>
#include <cstdlib>
int left, live, blocks;
unsigned order;
void step() { if (left-- == 0) throw 1; }
void *operator new(size_t n) { ++blocks; return malloc(n); }
void *operator new[](size_t n) { ++blocks; return malloc(n); }
void operator delete(void *p) noexcept { blocks -= p != nullptr; free(p); }
void operator delete[](void *p) noexcept { blocks -= p != nullptr; free(p); }
void operator delete(void *p, size_t) noexcept { blocks -= p != nullptr; free(p); }
void operator delete[](void *p, size_t) noexcept { blocks -= p != nullptr; free(p); }
void run(int);
int main() {
  for (int k = 0; k < 11; ++k)
    for (int n = 0;; ++n) {
      left = n, order = 0;
      bool done = true;
      try { run(k); } catch (int) { done = false; }
      if (live || blocks) { printf("run %d step %d: %d objects, %d blocks\n", k, n, live, blocks); live = blocks = 0; }
      printf("%x ", order);
      if (done) { printf("run %d: %d steps\n", k, n); break; }
    }
}
#else
extern int live;
extern unsigned order;
void step();
struct T {
  int v;
  T(int v = 0) : v(v) { step(); ++live; }
  T(const T &o) : v(o.v) { step(); ++live; }
  ~T() { --live, order = order * 31 + v; }
};
struct Two { T a, b; Two() : a(1), b(2) { step(); } };
struct Agg { T a; int i; T b; };
struct Arr { T t[3]; T u; };
// A constructor destroys the variant members that it has initialized, which the destructor does not.
struct Variants { union { T m; int i; }; T other; Variants() : m(1), other(2) { step(); } ~Variants() { m.~T(); } };
union Either { T t; int i; Either() : t(3) { step(); } ~Either() { t.~T(); } };
struct Initialized { union { T t[2] = {4, 5}; }; T u; ~Initialized() { t[1].~T(); t[0].~T(); } };
T make(int v) { T t(v); step(); return t; }
int use(T a, const T &b, T c) { step(); return a.v + b.v + c.v; }
int choose(bool b) { return (b ? T(1) : make(2)).v + (b && T(3).v ? 1 : 0); }
void run(int k) {
  int n = 2;
  switch (k) {
  case 0: { T a; { T b(a); step(); } T c = make(1); break; }
  case 1: { Two t; Two u = t; break; }
  case 2: { Agg g = {1, 2, T(3)}; Agg h = g; break; }
  case 3: { T a[2][2]; T b[3] = {1, T(2)}; break; }
  case 4: use(1, make(2), T(3)); break;
  case 5: delete new T(1); delete new Two; delete[] new T[3]; delete[] new T[n]; break;
  case 6: { Arr a; Arr b = a; break; }
  case 7: choose(true); choose(false); break;
  case 9: { Agg a[2] = {{1, make(2).v, 3}, {T(4), T(5).v, 6}}; T b[2][2] = {{7, make(8).v}, {T(9), T(10).v}}; break; }
  case 10: { Variants v; Either e; Initialized i; break; }
  case 8: for (int i = 0; i < 3; ++i) { T t(i); const T &r = make(i); if (i == 1) continue; step(); (void)r; } break;
  }
}
#endif
