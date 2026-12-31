// RUN: %S/Inputs/compare.sh %s %t output
// RUN: clang++ -w -DCALLEE -c %s -o %t.callee.ref.o && lamvil -w -fno-clang -DCALLEE -c %s -o %t.callee.o
// RUN: clang++ -w -DCALLER -c %s -o %t.caller.ref.o && lamvil -w -fno-clang -DCALLER -c %s -o %t.caller.o
// RUN: clang++ %t.callee.ref.o %t.caller.o -o %t.caller && %t.caller | diff %t.expected -
// RUN: clang++ %t.callee.o %t.caller.ref.o -o %t.callee && %t.callee | diff %t.expected -
extern "C" int printf(const char *, ...);
#define TRIVIAL __attribute__((trivial_abi))
// Who gets one as an argument destroys it.
struct TRIVIAL S {
  int v;
  S(int v) : v(v) { printf("S%d ", v); }
  S(const S &o) : v(o.v + 100) { printf("copy%d ", v); }
  S(S &&o) : v(o.v + 1000) { o.v = -1, printf("move%d ", v); }
  ~S() { printf("~S%d ", v); }
};
struct TRIVIAL Big {
  long a[4];
  Big(int v) : a{v, v, v, v} {}
  Big(const Big &o) : a{o.a[0] + 100} {}
  ~Big() { printf("~Big%ld ", a[0]); }
};
struct TRIVIAL Empty {
  Empty() {}
  Empty(const Empty &) { printf("copy "); }
  ~Empty() { printf("~Empty "); }
};
struct Whole {
  S s;
  int more;
};
struct N {
  ~N() { printf("~N "); }
};
// The attribute has no effect: N is passed by reference.
struct TRIVIAL Reference {
  N n;
  int v = 5;
  Reference() {}
  Reference(const Reference &) { printf("copy "); }
  ~Reference() { printf("~Reference "); }
};
struct Holds {
  S s;
  Holds(S s) : s(s) { printf("Holds "); }
};
struct Inherits : Holds {
  using Holds::Holds;
};
struct Virtual {
  virtual int f(S, int);
};
struct Second : N, Virtual {
  int f(S, int) override;
};
static_assert(__is_trivially_relocatable(S) && __is_trivially_relocatable(Whole) && !__is_trivially_copyable(S) &&
              !__is_trivially_relocatable(Reference));
using Callback = int (*)(S, int);

int two(S a, S b);
int unnamed(S, int x);
S same(S s);
S named(int v);
Whole whole(Whole w);
long big(Big b, S s);
Empty empty(int, Empty e);
int reference(Reference r);
S throws(S s, int x);
int variadic(S s, ...);
int call(Callback f);
Virtual &second();
#ifndef CALLER
int two(S a, S b) { return printf("two "), a.v * 10 + b.v; }
int unnamed(S, int x) { return printf("unnamed "), x; }
S same(S s) { return s; }
S named(int v) {
  S s(v);
  return s.v++, s;
}
Whole whole(Whole w) { return w.s.v++, w; }
long big(Big b, S s) { return b.a[3] + s.v; }
Empty empty(int, Empty e) { return e; }
int reference(Reference r) { return r.v; }
S throws(S s, int x) {
  S t(x);
  if (x == 1)
    throw 5;
  try {
    S u(8);
    if (x == 2)
      throw 6;
  } catch (int i) {
    printf("caught%d ", i);
  }
  return s;
}
int variadic(S s, ...) { return s.v; }
int call(Callback f) { return f(33, 4); }
int Virtual::f(S s, int x) { return s.v + x; }
int Second::f(S s, int x) { return printf("Second "), s.v - x; }
Virtual &second() {
  static Second s;
  return s;
}
#endif
#ifndef CALLEE
int bang(int x) { throw x; }
#define T(...)                                                                                                         \
  try {                                                                                                                \
    __VA_ARGS__;                                                                                                       \
  } catch (int i) {                                                                                                    \
    printf("catch%d", i);                                                                                              \
  }                                                                                                                    \
  printf("\n")
int main() {
  bool yes = true;
  T(printf("%d ", two(1, 2)));
  T(S s(3); printf("%d ", two(s, static_cast<S &&>(s))));
  T(two(4, bang(5)));
  T(two(bang(6), 7));
  T(yes ? two(8, bang(9)) : unnamed(10, 11));
  T(two(two(12, 13), two(14, 15)));
  T(unnamed(16, 17));
  T(S s = same(named(18)); printf("%d ", s.v));
  T(Whole w = whole({{19}, 1}); printf("%d ", w.s.v));
  T(printf("%ld ", big(20, 21)));
  T(Empty e = empty(1, Empty()));
  T(printf("%d ", reference(Reference())));
  T(throws(22, 0));
  T(throws(23, 1));
  T(throws(24, 2));
  T(printf("%d ", variadic(25, 1, 2.0)));
  T(printf("%d ", call([](S s, int x) { return s.v + x; })));
  T(printf("%d ", second().f(26, 2)));
  T(Inherits i(S(27)); printf("%d ", i.s.v));
  T(auto l = [s = S(28)](S t) { return s.v + t.v; }; printf("%d ", l(29)));
}
#endif
