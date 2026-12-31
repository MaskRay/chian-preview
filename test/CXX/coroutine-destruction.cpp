// A coroutine is destroyed in the middle of an expression: what exists already is destroyed, also without exceptions.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t output
// RUN: env CXXFLAGS='-std=c++20 -fno-exceptions' %S/Inputs/compare.sh %s %t output
#include <coroutine>
#include <initializer_list>
#include <stdio.h>
#include <stdlib.h>

struct Task {
  struct promise_type {
    Task get_return_object() { return {std::coroutine_handle<promise_type>::from_promise(*this)}; }
    std::suspend_never initial_suspend() { return {}; }
    std::suspend_always final_suspend() noexcept { return {}; }
    void return_void() {}
    void unhandled_exception() {}
  };
  std::coroutine_handle<promise_type> handle;
};
struct Value {
  int v;
  Value(int v) : v(v) { printf("Value(%d) ", v); }
  Value(const Value &) = delete;
  ~Value() { printf("~Value(%d) ", v); }
  static void *operator new(size_t size) { return printf("new "), malloc(size); }
  static void operator delete(void *p) { printf("delete "), free(p); }
};
struct [[clang::trivial_abi]] ByCallee : Value {
  using Value::Value;
};
struct Parts {
  Value a, b, c;
};
static void call(ByCallee, int, Value) {}

#define SUSPEND(value) (co_await std::suspend_always(), value)
Task parts() { Parts p{1, 2, SUSPEND(3)}; }
Task elements() { Value a[3]{1, 2, SUSPEND(3)}; }
Task allocated() { delete new Value(SUSPEND(1)); }
Task arguments() { call(1, SUSPEND(2), 3); }
Task extended() {
  const Value &a = (Value(1), SUSPEND(Value(2)));
  co_await std::suspend_always();
}
Task captures() {
  auto l = [a = Value(1), b = SUSPEND(2)] {};
}

int main() {
  for (auto *f : {parts, elements, allocated, arguments, extended, captures}) {
    f().handle.destroy();
    puts("");
    auto h = f().handle;
    h.resume(), printf("| "), h.destroy();
    puts("");
  }
}
