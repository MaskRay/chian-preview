// What throw and the handlers of try do.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
#define P(x) printf(#x " %d\n", int(x))
namespace std { typedef void (*terminate_handler)(); terminate_handler set_terminate(terminate_handler) noexcept; }
extern "C" [[noreturn]] void _exit(int); extern "C" int fflush(void *);
struct Log { const char *name; Log(const char *n) : name(n) { printf("+%s ", n); } Log(const Log &o) : name(o.name) { printf("copy %s ", name); } Log(Log &&o) : name(o.name) { printf("move %s ", name); } ~Log() { printf("-%s ", name); } };
struct Base { int b; Base(int i) : b(i) {} virtual ~Base() {} virtual int id() { return b; } }; struct Other { int o = 7; virtual ~Other() {} }; struct Derived : Other, Base { Derived(int i) : Base(i) {} int id() override { return -b; } };
struct Hidden : private Base { Hidden() : Base(1) {} }; struct Plain { int a[6]; }; struct Copy { int i; Copy(int i) : i(i) {} Copy(const Copy &o) : i(o.i + 1) { if (i == 100) throw 1; } }; enum Color { Red, Green = 5 };
struct Big { long a[8]; ~Big() noexcept(false) { if (a[0]) throw int(a[0]); } };
int thrower(int n) {
  Log l("local");
  switch (n) {
  case 0: throw 42; case 1: throw 2.5; case 2: throw "text"; case 3: throw Derived(3); case 4: throw new Derived(4); case 5: throw Hidden(); case 6: throw Plain{{1, 2, 3, 4, 5, 6}};
  case 7: throw Copy(10); case 8: throw Green; case 9: throw 'c'; case 10: throw thrower; case 11: throw nullptr; case 12: { int x = 3, *const p = &x; throw p; } case 13: throw &Plain::a; case 14: throw 1.5L; case 15: throw &Base::id; case 16: throw __int128(1) << 65; }
  return n;
}
void kinds(int n) {
  try { P(thrower(n)); }
  catch (int i) { P(i); } catch (double &d) { P(d * 2); d = 3; } catch (const char *s) { printf("%s\n", s ? s : "null"); } catch (Base &b) { P(b.id()); } catch (Base *b) { P(b->id()); P(b->b); delete b; }
  catch (Plain p) { P(p.a[5]); } catch (Copy c) { P(c.i); } catch (Color c) { P(c); } catch (char) { printf("char\n"); } catch (int (*f)(int)) { P(f(17)); }
  catch (int *&p) { P(*p == 3 || true); } catch (const int *p) { printf("const\n"); } catch (int (Plain::*m)[6]) { Plain p = {{9}}; P((p.*m)[0]); } catch (int (Base::*f)()) { Derived d(8); P((d.*f)()); } catch (long double l) { P(l * 2); } catch (...) { printf("other\n"); }
}
void pointers() { try { throw new Derived(5); } catch (Base *&p) { P(p->b); try { throw; } catch (Other *const &o) { P(o->o); delete o; } } }
int nested(int n) {
  Log a("a");
  for (int i = 0; i != 3; ++i) {
    Log b("b");
    try {
      Log c("c");
      if (n == 1) continue; if (n == 2) break; if (n == 3) return 3; if (n == 4) goto out;
      try { Log d("d"); throw n; } catch (long) { printf("no\n"); } catch (int &x) { Log e("e"); if (x == 5) throw; if (x == 6) throw 'x'; if (x == 7) return 7; if (x == 8) goto out; if (x == 9) break; x = 77; } 
      printf("after "); if (n == 10) throw 1u;
    } catch (char) { Log g("g"); printf("char "); } catch (int i) { P(i); } catch (...) { try { throw; } catch (unsigned u) { P(u); } }
  }
out:
  return 0;
}
struct Part { int n; Part(int n) : n(n) { if (n == 3) throw n; printf("P%d ", n); } ~Part() { printf("~P%d ", n); } };
struct Whole { Part a, b; Whole(int x) try : a(1), b(x) { printf("body "); if (x == 4) throw 4L; } catch (int i) { printf("failed %d ", i); } catch (long) { printf("long "); throw 5; } ~Whole() try { printf("end "); } catch (...) {} };
int whole(int x) try { Whole w(x); return 1; } catch (int i) { P(i); return x; }
struct Array { Part p[4]; }; int sum(int n) { return n ? throw n : 2; } const int &pick(bool b, const int &x) { return b ? x : throw 1; } Log choose(bool b) { return b ? Log("chosen") : throw b; }
void cleanup() noexcept { Log l("noexcept"); try { throw 1; } catch (int) {} } void silent() throw() {} void loud(); void (*loud_pointer)() = 0; struct Mem { int i; Log l; }; struct Nothing { int i; Log *l; }; struct NoCopy { NoCopy(); NoCopy(const NoCopy &) noexcept(false); };
struct Placed { int i; Placed(int i) : i(i) { if (i > 1) throw i; } void *operator new(decltype(sizeof 0) n, const int &a, long b = 5) { printf("new %d %ld\n", a, b); return ::operator new(n); } void operator delete(void *p, const int &a, long b) { printf("delete %d %ld\n", a, b); ::operator delete(p); } void operator delete(void *p) { ::operator delete(p); } };
void ends() { printf("terminate\n"); fflush(0); _exit(0); }
struct Leaf { int i; ~Leaf() { printf("~Leaf%d ", i); } }; struct Thrower { int i; Thrower(int i) : i(i) { if (i < 0) throw i; } }; struct Parts { Leaf a; Thrower t; Leaf b; Thrower u; }; struct Outer { Parts p; Thrower t; };
void elided(int i) { try { Outer o = {1, i == 0 ? -1 : 1, 2, i == 1 ? -2 : 1, i == 2 ? -3 : 1}; Parts a[2] = {{3, 1, 4, 1}, {5, -4, 6, 1}}; } catch (int e) { P(e); } }
// The handlers see the parameter, so it is not moved.
struct Moving { int i; Moving(int i) : i(i) {} Moving(const Moving &o) : i(o.i) { printf("copy%d ", i); } Moving(Moving &&o) : i(o.i) { printf("move%d ", i); o.i = 0; } };
void whole(Moving m) try { Moving n(m.i + 1); if (n.i > 5) throw n; throw m; } catch (Moving &) { P(m.i); }
// The variable of a handler is moved to the result, not made in its place, as the handler destroys it.
Log handled() { try { throw Log("handled"); } catch (Log l) { return l; } }
// Blocks that end alike, but unwind to other places.
int seen, last; __attribute__((noinline)) void raise(int i) { printf("raise%d ", i); if (i == 4) throw i; }
__attribute__((noinline)) int alike(int x) {
  try {
    switch (x) {
    case 0: { Log s("a"); raise(4); seen = 1; last = x; } break;
    case 1: { Log s("b"); raise(4); seen = 1; last = x; } break;
    case 2: raise(4); seen = 1; last = x; break;
    case 3: try { raise(4); seen = 1; last = x; } catch (int i) { printf("inner "); seen = 2; last = x; } break;
    case 4: raise(3); raise(4); seen = 1; last = x; break;
    default: raise(2); seen = 1; last = x; break;
    }
  } catch (int) { printf("outer "); return seen; }
  return last;
}
// Arguments on the stack below an array of variable size.
__attribute__((noinline)) int eighth(int, int, int, int, int, int, int, int h) { if (h > 2) throw h; return h; }
int below(int n) { int v[n]; v[n - 1] = n; try { v[0] += eighth(1, 2, 3, 4, 5, 6, 7, n); } catch (int i) { v[0] = i * 10; } return v[0] + v[n - 1]; }
int main(int argc, char **) {
  for (int i = 1; i != 5; ++i) P(below(i));
  for (int i = 0; i != 4; ++i) elided(i);
  for (int i = 0; i != 18; ++i) kinds(i);
  pointers(); for (int i = 1; i != 11; ++i) { try { P(nested(i)); } catch (int i) { printf("out %d\n", i); } }
  for (int i = 2; i != 5; ++i) P(whole(i));
  try { P(sum(0)); sum(3); } catch (int i) { P(i); } int seven = 7; P(&pick(true, seven) == &seven); try { pick(false, 1); } catch (int) { printf("pick\n"); } try { choose(true); choose(false); } catch (bool b) { P(b); }
  try { Log l("moved"); throw l; } catch (const Log &l) { printf("%s\n", l.name); } { Log outer("outer"); try { throw outer; } catch (Log l) { printf("by value\n"); } }
  try { throw Log("temporary"); } catch (Log &) {} try { new Array{{1, 2, 3, 4}}; } catch (int) { printf("array\n"); } try { Big b; b.a[0] = 6; } catch (int i) { P(i); }
  cleanup(); P(noexcept(cleanup())); P(noexcept(loud())); P(noexcept(silent())); P(noexcept(throw 1)); P(noexcept(1 + argc)); P(noexcept(new int)); P(noexcept(Plain())); P(noexcept(Log("x"))); P(noexcept(loud_pointer())); P(noexcept(static_cast<decltype(argc + (loud(), 1))>(sizeof(new int)))); P(noexcept(static_cast<decltype(argc)>((loud(), 1)))); P(noexcept(Nothing(Nothing()))); P(noexcept(NoCopy(*(NoCopy *)0)));
  try { try { throw 1; } catch (int) { throw; } } catch (...) { printf("again\n"); }
  delete new (3) Placed(1); try { new (4) Placed(2); } catch (int) {} try { new (seven, 6) Placed(3); } catch (int) {}
  whole(Moving(1)); whole(Moving(5)); { Log l = handled(); printf("\n"); }
  for (int i = 0; i < 6; ++i) P(alike(i));
  std::set_terminate(ends); try { throw Copy(99); } catch (Copy c) { P(c.i); }
}
