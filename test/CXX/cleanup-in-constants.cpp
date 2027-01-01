// The functions of __attribute__((cleanup)) run in constant expressions, too, before the destructor. clang ignores them.
// RUN: lamvil++ -fno-clang -std=c++20 %s -o %t && %t
// RUN: not lamvil++ -fno-clang -std=c++20 -fsyntax-only -DNOT_CONSTEXPR %s 2>&1 | FileCheck %s
struct Object {
  long &log;
  constexpr ~Object() { log = log * 10 + 1; }
};
constexpr void ofObject(Object *o) { o->log = o->log * 10 + 2; }
constexpr int ofPointer(long **p) { return **p = **p * 10 + 3; }
constexpr void ofAny(const void *) {}
constexpr long value(const long &n) { return n; }
constexpr long run(int n, long &log) {
  __attribute__((cleanup(ofObject))) Object o{log};
  for (int i = 0; i < n; ++i) {
    __attribute__((cleanup(ofPointer))) long *p = &log;
    if (i == 1)
      continue;
    if (i == 3)
      break;
    log = log * 10 + 5;
  }
  __attribute__((cleanup(ofAny))) long *q = &log;
  if (n == 2)
    return value(log);
  log = log * 10 + 6;
  return n;
}
constexpr long both(int n) {
  long log = 0;
  const long result = run(n, log);
  return result * 1000000000 + log;
}
static_assert(both(0) == 621);
static_assert(both(1) == 1000053621);
static_assert(both(2) == 533000053321);
static_assert(both(4) == 4533533621);
#ifdef NOT_CONSTEXPR
void ofInt(int *) {}
constexpr int f(int n) {
  __attribute__((cleanup(ofInt))) int i = n;
  return i;
}
// CHECK: error: {{.*}}call of a function that is not constexpr: 'ofInt'
static_assert(f(1) == 1);
#endif
int main() {
  volatile int n = 0;
  if (both(n) != 621 || both(n + 1) != 1000053621 || both(n + 2) != 533000053321 || both(n + 4) != 4533533621)
    return 1;
}
