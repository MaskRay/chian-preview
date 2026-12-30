// What the passes cannot take goes to LLVM, with always_inline functions still
// inlined: @only_inlined has no definition elsewhere.
// RUN: lamvil++ -std=c++20 -O0 -fclang -stats %s -o %t0 2>&1 | FileCheck %s && %t0
// RUN: lamvil++ -std=c++20 -O2 -fclang -stats %s -o %t2 2>&1 | FileCheck %s && %t2
// CHECK: stats	functions	{{[1-9]}}
// CHECK: stats	passes: address of a block	1

// A coroutine sends the whole file to clang.
// RUN: lamvil++ -std=c++20 -DCORO -O2 -stats %s -o %t3 2>&1 | FileCheck %s --check-prefix=CORO && %t3
// RUN: not lamvil++ -std=c++20 -DCORO -emit-llvm %s -o %t.ll 2>&1 | FileCheck %s --check-prefix=ERROR
// RUN: not lamvil++ -std=c++20 -DCORO -fno-clang -fnew-frontend -c %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=NAMED
// CORO: stats	file: coroutine	1
// NAMED: coroutine is not supported yet
// ERROR: error: the file needs a feature that is not supported yet

// lamvil's own front end sends what it does not support to clang, too.
// RUN: lamvil++ -std=c++14 -DSPEC=1 -O0 -stats %s -o %t4 2>&1 | FileCheck %s --check-prefix=SPEC && %t4
// RUN: seq 4 | xargs -I{} sh -c 'lamvil++ -std=c++14 -DSPEC={} -fno-clang -c %s -o /dev/null 2>&1; true' | FileCheck %s --check-prefix=NONE
// SPEC: stats	front end: dynamic exception specifications	1
// NONE-COUNT-4: dynamic exception specifications is not supported yet

extern inline __attribute__((gnu_inline, always_inline)) int only_inlined(int x) { return x + 1; }

__attribute__((noinline)) int computed_goto(int n) {
  static void *const targets[] = {&&a, &&b};
  goto *targets[n];
a:
  return only_inlined(0);
b:
  return 5;
}

struct Error {
  int value;
};
__attribute__((noinline)) void thrower(int n) {
  if (n)
    throw Error{n};
}

#ifdef SPEC
struct Base {
  int b;
  virtual void f() throw(Error) __attribute__((cold));
#if SPEC == 1
  Base() throw(Error) : b(1) {}
#elif SPEC == 2
  Base() throw(Error) try : b(1) {
  } catch (...) {
  }
#endif
};
struct Derived : Base {
#if SPEC == 3
  void f() throw(Error) override {}
#endif
};
#if SPEC == 4
void Base::f() throw(Error) {}
#endif
#endif

#ifdef CORO
#include <coroutine>
struct Task {
  struct promise_type {
    Task get_return_object() { return {}; }
    std::suspend_never initial_suspend() { return {}; }
    std::suspend_never final_suspend() noexcept { return {}; }
    void return_void() {}
    void unhandled_exception() {}
  };
};
Task task(int &x) {
  x = 1;
  co_return;
}
#else
void task(int &x) { x = 1; }
#endif

int main() {
  int x = 0;
  task(x);
  try {
    thrower(3);
  } catch (Error &e) {
    x += e.value;
  }
  return !(x == 4 && computed_goto(0) == 1 && computed_goto(1) == 5);
}
