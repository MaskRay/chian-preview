// Jumps out of statement expressions destroy what the expression around them has made so far.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t output
// RUN: env CXXFLAGS="-std=c++20 -fno-exceptions" %S/Inputs/compare.sh %s %t output
extern "C" int printf(const char *, ...);
struct A {
  int n;
  A(int n) : n(n) { printf("%d ", n); }
  A(const A &a) : n(a.n) { printf("copy %d ", n); }
  ~A() { printf("~%d ", n); }
};
struct B {
  A a, b, c;
};
struct Nested {
  B b;
  A a[2][2];
};
struct Reference {
  const A &a;
  int i;
};
struct __attribute__((trivial_abi)) Passed {
  A a;
};
void take(A, int, const A &) {}
void takePassed(Passed, int, Passed) {}
int returned(int n) {
  B b = {A(1), A(({
           if (n)
             return 5;
           2;
         })),
         A(3)};
  return b.b.n;
}

int main() {
  {
    B b = {A(1), A(2), A(({
             goto members;
             3;
           }))};
  }
members:
  printf("members\n");
  {
    Nested n = {{A(1), A(2), A(3)}, {{A(4), A(5)}, {A(6), A(({
                                                      goto elements;
                                                      7;
                                                    }))}}};
  }
elements:
  printf("elements\n");
  {
    Reference r = {A(1), ({
                     goto extended;
                     2;
                   })};
  }
extended:
  printf("extended\n");
  {
    A x(1);
    auto l = [x, y = A(({
                   goto captures;
                   2;
                 }))] {};
  }
captures:
  printf("captures\n");
  {
    A *p = new A[3]{A(1), A(2), A(({
                      goto allocated;
                      3;
                    }))};
  }
allocated:
  printf("new\n");
  // The label is in the scope of the temporaries.
  take(A(1), ({
         goto arguments;
         2;
       }),
       A(3));
arguments:
  printf("arguments\n");
  takePassed({A(1)}, ({
               goto passed;
               2;
             }),
             {A(3)});
passed:
  printf("arguments that the callee destroys\n");
  (void)B{A(1), A(({
            B b = {A(2), A(({
                     goto two;
                     3;
                   })),
                   A(4)};
            5;
          })),
          A(6)};
two:
  printf("two levels\n");
  for (int i = 0; i != 3; ++i) {
    B b = {A(10 * i), A(({
             if (i == 0)
               continue;
             if (i == 2)
               break;
             1;
           })),
           A(5)};
  }
  printf("loop\n");
  int k = 0;
again:
  // Those around a jump stay when it does not leave the statement expression.
  (void)B{A(k), A(({
            A inner(20);
            if (k == 0)
              goto inside;
            if (++k < 3)
              goto again;
          inside:
            ++k;
          })),
          A(30)};
  if (k < 2)
    goto again;
  printf("back and inside\n");
  printf("%d ", returned(1));
  printf("%d\n", returned(0));
}
