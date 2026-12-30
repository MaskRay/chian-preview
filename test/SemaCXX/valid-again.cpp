// RUN: %S/Inputs/verify.py %s -std=c++20
// Code that was refused. expected-no-diagnostics
namespace offsets {
template <typename T> struct AU {
  union {
    int i;
    float f;
  };
};
template <typename T> void ta() { int array1[__builtin_offsetof(AU<T>, f) == 0 ? 1 : -1]; }
template void ta<int>();
template <typename T> void tb() { int array2[__builtin_offsetof(AU<int>, f) == 0 ? 1 : -1]; }
template <typename T> struct NC {
  static const int v = __builtin_offsetof(AU<char>, f);
};
} // namespace offsets
namespace requirements {
template <class T> constexpr bool dflt = __is_constructible(T);
template <int N> struct Ext {
  static constexpr int dyn() { return N; }
};
template <int N> struct Span {
  using E = Ext<N>;
  static constexpr int dyn() noexcept { return E::dyn(); }
  constexpr Span()
    requires(dyn() > 0) && dflt<int>
  = default;
  constexpr Span(const Span &) = default;
  constexpr Span(int) {}
  int x = dyn();
};
static_assert(Span<3>::dyn() == 3);
template <class T> int f() {
  if constexpr (Span<4>::dyn() > 0)
    return 1;
  return 0;
}
int k = f<int>();
static_assert(!dflt<Span<0>>);
static_assert(dflt<Span<4>>);
} // namespace requirements
namespace conversions {
struct I {
  operator int **() const;
  template <class T> operator T *() const;
  operator int *&();
};
void f(I i) {
  (void)i.operator int **();
  (void)i.operator int *&();
  int **p = i.operator int **();
}
struct P {
  operator void **() const;
  operator int() const;
};
template <class T> void g(const T &t) {
  static_assert(__is_same(decltype(t.operator void **()), void **));
  (void)(t.operator int() * 2);
}
template void g(const P &);
template <class T> struct O {
  operator T *() const;
  operator void **() const;
};
void h(const O<void *> &o, const O<int> &q) {
  (void)q.operator void **();
  (void)q.operator int *();
}
struct Q {
  operator int *&();
  operator int *const &() const;
  operator int() &;
  operator int() &&;
};
int (Q::*m)() & = &Q::operator int;
struct R : I {
  int **r() { return operator int **(); }
  int **s() const { return this->I::operator int **(); }
};
} // namespace conversions
namespace repeated_externs {
int h2() {
  {
    extern int c[100];
  }
  extern int c[];
  return c[1];
}
int h3() {
  {
    extern int d;
  }
  extern int d;
  return d;
}
int h4() {
  {
    extern int e;
    e = 1;
  }
  {
    extern int e;
    return e;
  }
}
int h5() {
  {
    int f();
  }
  int f();
  return f();
}
int h6() {
  extern int g;
  extern int g;
  {
    extern int g;
    return g;
  }
}
void h7() { extern int k; }
int k;
int k1 = k;
} // namespace repeated_externs
namespace empty_arrays {
template <typename T> struct A {
  union {
    int i;
    float f;
  };
};
int b[__builtin_offsetof(A<int>, f) == 0 ? 1 : -1];
struct P {
  union {
    int i;
    float f;
  };
};
int b2[__builtin_offsetof(P, f) == 0 ? 1 : -1];
int a0[] = {};
void g() {
  int a1[] = {};
  static int a2[] = {};
}
static_assert(sizeof(a0) == 0);
struct S {
  S(int);
  ~S();
};
S s0[] = {};
void g2() {
  S s1[] = {};
  for (S &s : s1) (void)s;
  auto *p = new int[]{};
  delete[] p;
}
} // namespace empty_arrays
