// Two coroutines that resume each other need no stack.
// RUN: lamvil++ -std=c++20 -fno-clang -O0 %s -o %t0 && %t0
// RUN: lamvil++ -std=c++20 -fno-clang -O1 %s -o %t1 && %t1
// RUN: lamvil++ -std=c++20 -fno-clang -O2 %s -o %t2 && %t2
#include <coroutine>

struct Player {
  struct promise_type {
    std::coroutine_handle<> other;
    Player get_return_object() { return {std::coroutine_handle<promise_type>::from_promise(*this)}; }
    std::suspend_always initial_suspend() { return {}; }
    std::suspend_always final_suspend() noexcept { return {}; }
    void return_void() {}
    void unhandled_exception() {}
  };
  std::coroutine_handle<promise_type> handle;
};
struct Pass : std::suspend_always {
  std::coroutine_handle<> await_suspend(std::coroutine_handle<Player::promise_type> h) { return h.promise().other; }
};
Player play(int &count) {
  while (count--)
    co_await Pass();
}

int main() {
  int count = 2000000;
  Player a = play(count), b = play(count);
  a.handle.promise().other = b.handle, b.handle.promise().other = a.handle;
  a.handle.resume();
  const bool is_right = count == -1 && a.handle.done() + b.handle.done() == 1;
  a.handle.destroy(), b.handle.destroy();
  return !is_right;
}
