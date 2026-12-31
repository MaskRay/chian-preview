// What a reference or "this" denotes may be unknown in a constant expression that does not read it (P2280).
// RUN: lamvil -fno-clang -std=c++23 -c %s -o /dev/null
// RUN: not lamvil -fno-clang -std=c++23 -ferror-limit=0 -DERRORS -c %s -o /dev/null 2>&1 | FileCheck %s --implicit-check-not=error:
// RUN: not lamvil -fno-clang -std=c++20 -c %s -o /dev/null
struct S {
  int n;
  constexpr int size() const { return 3; }
  constexpr int get() const { return n; }
  constexpr const S *self() const { return this; }
  constexpr virtual int kind() const { return 1; }
  void members() {
    static_assert(size() == 3 && this->size() == 3);
    [this] { static_assert(size() == 3); }();
    [*this] { static_assert(size() == 3); }();
    [&] { [&] { static_assert(size() == 3); }(); }();
#ifdef ERRORS
    // CHECK-DAG: [[#@LINE+1]]:{{.*}}error: static assertion expression is not an integral constant expression
    static_assert(get() == 1);
    // CHECK-DAG: [[#@LINE+1]]:{{.*}}error: static assertion expression is not an integral constant expression
    static_assert(kind() == 1);
    // CHECK-DAG: [[#@LINE+1]]:{{.*}}error: static assertion expression is not an integral constant expression
    [this] { static_assert(get() == 1); }();
    // CHECK-DAG: [[#@LINE+1]]:{{.*}}error: constexpr variable 'p' must be initialized by a constant expression
    constexpr const S *p = self();
#endif
  }
};

void parameters(S &s) {
  static_assert(s.size() == 3);
  [&] { static_assert(s.size() == 3); }();
  [&] { [&] { static_assert(s.size() == 3); }(); }();
#ifdef ERRORS
  // CHECK-DAG: [[#@LINE+1]]:{{.*}}error: static assertion expression is not an integral constant expression
  [&] { static_assert(s.n == 3); }();
#endif
}
