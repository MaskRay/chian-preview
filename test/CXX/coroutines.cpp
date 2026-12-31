// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
// RUN: not lamvil++ -std=c++17 -DNAMES -c %s -o /dev/null 2>&1 | FileCheck %s
#ifdef NAMES
// CHECK: undeclared identifier '__builtin_coro_done'
bool b = __builtin_coro_done(nullptr);
#else
// The builtins of <coroutine>, on frames that are made by hand.
#include <coroutine>
#include <stdio.h>

struct alignas(64) Aligned {
  int value;
};
template <class Promise> struct Frame {
  void (*resume)(Frame *);
  void (*destroy)(Frame *);
  Promise promise;
};
template <class Promise> void resume(Frame<Promise> *f) {
  printf("resume %d\n", ++f->promise.value);
  if (f->promise.value == 3)
    f->resume = nullptr;
  if (f->promise.value == 7)
    throw 7;
}
template <class Promise> void destroy(Frame<Promise> *f) { printf("destroy %d\n", f->promise.value); }

struct Small {
  int value;
};
template <class Promise> void test(int value) {
  Frame<Promise> f{resume<Promise>, destroy<Promise>, {value}};
  auto h = std::coroutine_handle<Promise>::from_address(&f);
  h.resume();
  printf("%d %d %d\n", h.done(), &h.promise() == &f.promise,
         std::coroutine_handle<Promise>::from_promise(f.promise) == h);
  h();
  printf("%d\n", h.done());
  h.destroy();
}

int main() {
  test<Small>(1);
  test<Aligned>(1);
  try {
    test<Small>(5);
  } catch (int i) {
    printf("caught %d\n", i);
  }
  // libstdc++ has a frame of its own for noop_coroutine().
  auto n = std::coroutine_handle<>::from_address(__builtin_coro_noop());
  n.resume(), n.destroy();
  printf("%d %d %d\n", n.done(), bool(n), n == std::noop_coroutine());
  static_assert(!noexcept(__builtin_coro_resume(nullptr)) && !noexcept(n.destroy()) && noexcept(n.done()));
}
#endif
