// RUN: env CXXFLAGS=-std=c++23 %S/Inputs/compare.sh %s %t
// Declarations that were refused, or found something else.

// A class without a name that has a base.
struct S {
  virtual int f() { return 1; }
};
static struct : S {
  int f() override { return 7; }
} unnamed;

// "auto" that only stands for a result behind "->" is no parameter of a template.
template <class T> int d(T x, auto (*p)()->decltype(x())) { return p(); }
template <class T> int e(auto (*p)(T y)->decltype(y())) { return 2; }
int three() { return 3; }
int call(int (*y)()) { return y(); }

// Each element of N has its own type.
template <class... T, T... N> int packs(T (&...)[N]) { return (0 + ... + int(N)) + sizeof...(T); }
int one[] = {1};
long two[] = {1, 2};

// Members whose names are in parentheses.
template <class T> struct M {
  static int (*f)();
  static int a[2];
  static int (&r)[2];
};
template <class T> int (*M<T>::f)() = [] { return 5; };
template <class T> int M<T>::a[2] = {1, 2};
template <class T> int (&M<T>::r)[2] = M<T>::a;

// A friend of a local class is one of the block.
int friends() {
  class Secret {
    int v = 4;
    friend class Near;
    friend struct Other;
  };
  class Near {
  public:
    int f(Secret s) { return s.v; }
  };
  struct Other {
    int f(Secret s) { return s.v * 2; }
  };
  return Near().f(Secret()) + Other().f(Secret());
}

struct Both {
  static int f(Both) { return 1; }
  int g(this Both) { return 2; }
};

// The parameters are visible in default arguments, and hide other names.
long x = 5;
int size(char x, int y = sizeof(x)) { return y; }
template <class T> int second(T a, decltype(a) b = {}, int c = sizeof(b)) { return c; }
int inner(int x, int y = [](int x) { return x; }(3), int z = sizeof(x)) { return y + z; }
template <class... T> int many(T... a, int n = sizeof...(a)) { return n; }

int main() {
  if (static_cast<S &>(unnamed).f() != 7)
    return 1;
  if (d(three, three) + e<int (*)()>(call) != 5)
    return 2;
  if (packs(one, two) != 5)
    return 3;
  if (M<int>::f() + M<int>::r[1] != 7)
    return 4;
  if (friends() != 12)
    return 5;
  if (Both::f({}) + Both().g() != 3)
    return 6;
  if (size('a') != 1 || second('a') != 1 || second(1L) != 8 || inner(1) != 7 || many<int, int>(1, 2) != 2)
    return 7;
}
