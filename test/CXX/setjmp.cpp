// A call of setjmp in a try block is an invoke. Values that live after it keep their stack slots.
// RUN: %S/Inputs/compare.sh %s %t
// RUN: lamvil++ -w -fno-clang -verify -O1 %s -o %t.O1 && %t.O1 | diff %t.expected -
extern "C" int printf(const char *, ...);
extern "C" int _setjmp(long *);
extern "C" [[noreturn]] void longjmp(long *, int);
long buffer[64];
[[noreturn, gnu::noinline]] void jump() { longjmp(buffer, 1); }
[[gnu::noinline]] int next(int x) { return x * 7 + 3; }

#define TEN(F, n) F(n##0) F(n##1) F(n##2) F(n##3) F(n##4) F(n##5) F(n##6) F(n##7) F(n##8) F(n##9)
#define ALL(F) TEN(F, 1) TEN(F, 2) TEN(F, 3) TEN(F, 4)
#define KEPT(n) int kept##n = next(n);
#define OTHER(n) int other##n = next(-n);
#define ADD_KEPT(n) sum = next(sum + kept##n);
#define ADD_OTHER(n) sum = next(sum + other##n);

int run(int sum) {
  try {
    ALL(KEPT)
    if (!_setjmp(buffer)) {
      ALL(OTHER)
      if (sum)
        sum = next(sum);
      ALL(ADD_OTHER)
      printf("%d\n", sum);
      jump();
    }
    sum = 0;
    ALL(ADD_KEPT)
    return sum;
  } catch (int) {
    return -1;
  }
}

int main() { printf("%d\n", run(1)); }
