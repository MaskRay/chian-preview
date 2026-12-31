// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
// The temporaries of an expression die at its end although a statement expression in it has full-expressions.
#include <cstdio>

struct D {
  int k;
  D(int k) : k(k) { printf("+%d ", k); }
  D(const D &o) : k(o.k + 10) { printf("+%d ", k); }
  ~D() { printf("-%d ", k); }
  int get() const { return k; }
};

#define VALUE int(D(a).get() || ({ D q(3); q.k; }))

void statements(int a) {
  int r = VALUE;
  printf("init\n");
  if (VALUE)
    printf("if\n");
  if (D s(7); VALUE)
    printf("if with an object\n");
  switch (VALUE) {
  case 1:
    printf("switch\n");
  }
  while (VALUE) {
    printf("while\n");
    break;
  }
  do
    printf("do\n");
  while (!VALUE);
  for (int i = VALUE; VALUE && i < 2; i += VALUE)
    printf("for\n");
  D object(VALUE);
  D list{VALUE};
  a = VALUE + 1;
  printf("end %d\n", r);
}

int returned(int a) { return VALUE; }

int operands(int a) {
  int r = D(a).get() + ({ D q(4); q.k; });
  r += ({ D q(5); q.k; }) + D(a).get();
  int s = ({ D q(6); q; }).get() + D(a).get();
  int t = D(a).get() ? ({ D(8).get(); }) : 0;
  return r + s + t;
}

int main() {
  statements(2);
  statements(0);
  printf("return %d\n", returned(2));
  printf("operands %d\n", operands(1));
}
