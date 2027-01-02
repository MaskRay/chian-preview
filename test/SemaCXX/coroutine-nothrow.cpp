// A coroutine whose allocation can fail needs std::nothrow. An error in its declaration is the only one.
// RUN: not lamvil++ -fno-clang -std=c++20 -ferror-limit=0 -fsyntax-only %s 2>&1 | FileCheck %s --implicit-check-not=error:
namespace std {
struct nothrow_t {};
// CHECK: :[[#@LINE+1]]:{{.*}} error: unknown type name 'unknown'
extern const unknown nothrow;
template <class R, class...> struct coroutine_traits {
  using promise_type = typename R::promise_type;
};
template <class = void> struct coroutine_handle {
  static coroutine_handle from_address(void *) noexcept;
};
template <> struct coroutine_handle<> {
  template <class P> coroutine_handle(coroutine_handle<P>) noexcept;
};
struct suspend_always {
  bool await_ready() noexcept;
  void await_suspend(coroutine_handle<>) noexcept;
  void await_resume() noexcept;
};
} // namespace std
struct Task {
  struct promise_type {
    Task get_return_object();
    std::suspend_always initial_suspend();
    std::suspend_always final_suspend() noexcept;
    void unhandled_exception();
    void return_void();
    static Task get_return_object_on_allocation_failure();
  };
};
Task f() { co_return; }
