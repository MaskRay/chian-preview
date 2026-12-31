// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
// The temporaries of the operand are destroyed before the jump.
extern "C" int printf(const char *, ...);
struct T {
  int t;
  T(int t) : t(t) { printf("T%d ", t); }
  T(const T &o) : t(o.t + 1) { printf("copy%d ", t); }
  ~T() { printf("~T%d ", t); }
};
struct Table {
  void *p[3];
  void *operator[](T t) { return p[t.t % 3]; }
  void *at(const T &t) { return p[t.t % 3]; }
};

void f(T y) {
  static Table x{{&&l0, &&l1, &&l2}};
  int n = 0;
  goto *x[y];
l0:
  printf("l0 ");
  if (n++ < 2)
    goto *x.at(T(n));
  return;
l1:
  printf("l1 ");
  if (n++ < 3)
    goto *x.at(n);
  return;
l2:
  printf("l2 ");
  if (n++ < 4)
    goto *(T(7), x.at(T(n + 1)));
}

template <class U> void g() {
  static Table x{{&&l0, &&l0, &&l1}};
  int n = 0;
l0:
  if (n++ < 3)
    goto *x[U(n)];
l1:
  printf("end ");
}

// "goto *&&l;" is "goto l;", which destroys what it leaves.
int h() {
  {
    T t(20);
    goto *&&l;
  }
l:
  return 1;
}

int main() {
  f(T(0));
  f(T(1));
  g<T>();
  g<int>();
  printf("%d\n", h());
}
