// RUN: env CXXFLAGS=-std=c++20 LAMVILFLAGS=-DCHECKS_ALIGNMENT %S/Inputs/compare.sh %s %t output
#include <coroutine>
#include <exception>
#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <utility>

static int num_frames, num_alive;
static size_t frame_size;
struct Value {
  int v;
  Value(int v) : v(v) { ++num_alive, printf("Value(%d) ", v); }
  Value(Value &&o) : v(std::exchange(o.v, -1)) { ++num_alive, printf("move(%d) ", v); }
  Value(const Value &o) : v(o.v) { ++num_alive, printf("copy(%d) ", v); }
  ~Value() { --num_alive, printf("~Value(%d) ", v); }
};

// Every coroutine is run up to each of its suspensions, and destroyed there.
static std::coroutine_handle<> waiting;
template <class T> struct Later {
  T value;
  bool await_ready() { return false; }
  void await_suspend(std::coroutine_handle<> h) { waiting = h; }
  T await_resume() { return std::move(value); }
};
template <class T> Later<T> later(T value) { return {std::move(value)}; }
struct Failing : std::suspend_always {
  void await_suspend(std::coroutine_handle<> h) { waiting = h; }
  int await_resume() { throw 7; }
};

struct Task {
  struct promise_type {
    int value = 0;
    std::exception_ptr exception;
    std::coroutine_handle<> next;
    void *operator new(size_t size) { return ++num_frames, frame_size = size, malloc(size); }
    void operator delete(void *p, size_t) { --num_frames, free(p); }
    Task get_return_object() { return {std::coroutine_handle<promise_type>::from_promise(*this)}; }
    std::suspend_always initial_suspend() { return {}; }
    auto final_suspend() noexcept {
      struct Final : std::suspend_always {
        std::coroutine_handle<> await_suspend(std::coroutine_handle<promise_type> h) noexcept {
          return h.promise().next ? h.promise().next : std::noop_coroutine();
        }
      };
      return Final();
    }
    Later<int> yield_value(int v) { return printf("yield %d ", v), later(v + 1); }
    void return_value(int v) { value = v; }
    void unhandled_exception() { exception = std::current_exception(); }
  };
  std::coroutine_handle<promise_type> handle;
  Task(std::coroutine_handle<promise_type> h) : handle(h) {}
  Task(Task &&o) : handle(std::exchange(o.handle, {})) {}
  ~Task() { handle ? handle.destroy() : void(); }
  bool await_ready() { return false; }
  std::coroutine_handle<> await_suspend(std::coroutine_handle<> h) { return handle.promise().next = h, handle; }
  int await_resume() {
    if (handle.promise().exception)
      std::rethrow_exception(handle.promise().exception);
    return handle.promise().value;
  }
};

// Values that are computed before a suspension and used after it.
static int digits(int a, int b, bool c, double d, const Value &e) {
  return a + 10 * b + 100 * c + 1000 * d + 1e5 * e.v;
}
Task operands(int x) {
  co_return digits(x + 1, co_await later(3), x < 4, x * 1.5, Value(co_await later(4)));
}
// Temporaries that only one way makes.
Task conditions(int x) {
  const int a = x > 1 ? co_await later(Value(2)), 5 : (co_await later(Value(3))).v;
  co_return a + ((x && co_await later(true)) || co_await later(false)) + (co_await later(Value(4))).v;
}
struct Parts {
  Value a, b;
  int c;
  Value d;
};
Task partly_made() {
  Parts p{Value(1), co_await later(Value(2)), co_await later(7), Value(co_await later(3))};
  Value *const q = new Value(co_await later(p.a.v + p.b.v));
  const int v = q->v + p.d.v;
  delete q;
  co_return v;
}
Task extended() {
  const Value &a = Value(co_await later(6));
  auto &&b = co_await later(Value(8));
  co_return a.v + b.v + co_await later(0);
}
Task loops(int n) {
  int sum = 0;
  for (int i = 0; i != n; ++i) {
    Value v(i);
    if (i == 1)
      continue;
    switch (co_await later(i)) {
    case 2:
      sum += co_yield i;
      break;
    case 3:
      co_return sum;
    default:
      sum += 10;
    }
  }
  co_return -1;
}
struct alignas(64) Wide {
  int x[16];
};
Task over_aligned() {
  Wide a{{1}}, b = co_await later(a);
#ifdef CHECKS_ALIGNMENT // clang only gives them 16 bytes.
  if (reinterpret_cast<size_t>(&a) % 64 || reinterpret_cast<size_t>(&b) % 64)
    co_return -1;
#endif
  co_return b.x[0];
}
Task other_values(_Complex double z, long double d) {
  struct {
    unsigned a : 3, b : 5;
  } s{};
  s.a = co_await later(5), s.b += co_await later(9);
  z = z * co_await later(2.0) + co_await later(z);
  co_return s.a + s.b + int(__imag__ z) + int(d * co_await later(2));
}
Task handlers(bool fails) {
  int r = 0;
  try {
    Value v(1);
    r = fails ? co_await Failing() : co_await later(2);
  } catch (int i) {
    r = i;
  }
  co_return r + co_await later(10);
}
Task throwing(Value) {
  Value v(5);
  co_return co_await Failing();
}
Task nested(Value v) {
  try {
    co_return co_await throwing(std::move(v));
  } catch (int) {
    printf("caught ");
  }
  co_return co_await loops(4);
}
struct Object {
  int m = 40;
  Task method(int x) const { co_return m + co_await later(x); }
  template <class T> auto lambda(T x) {
    return [this, x](T y) -> Task { co_return m + x * co_await later(y); };
  }
};

template <class Fn> static void test(const char *name, Fn fn) {
  bool is_done = false;
  for (int count = 0; !is_done; ++count) {
    printf("%s, %d: ", name, count);
    {
      Task t = fn();
      t.handle.resume();
      for (int i = 0; i != count; ++i)
        waiting.resume();
      if ((is_done = t.handle.done()))
        try {
          printf("result %d ", t.await_resume());
        } catch (int i) {
          printf("exception %d ", i);
        }
    }
    printf("left %d %d\n", num_frames, num_alive);
  }
}

// The order of what happens around the body, with an exception at each step.
static int step, last_step;
static void next(const char *what) {
  printf(" %s", what);
  if (step++ == last_step)
    printf(" throw"), throw 1;
}
struct Loud {
  const char *name;
  ~Loud() { printf(" ~%s", name); }
};
struct Param : Loud {
  Param(const char *name) : Loud{name} {}
  Param(Param &&) : Loud{"copy"} { next("copy"); }
};
template <bool Waits, bool Rethrows> struct Result {
  struct promise_type : Loud {
    promise_type() : Loud{"promise"} { next("promise"); }
    void *operator new(size_t size) { return printf(" new"), malloc(size); }
    void operator delete(void *p) { printf(" delete"), free(p); }
    struct Object : Loud {
      std::coroutine_handle<> handle;
      // clang destroys a suspended coroutine if this throws.
      operator Result() { return printf(" convert"), Result{handle}; }
    };
    Object get_return_object() {
      next("object");
      return {{"object"}, std::coroutine_handle<promise_type>::from_promise(*this)};
    }
    struct Initial : Loud {
      bool await_ready() { return next("ready"), !Waits; }
      void await_suspend(std::coroutine_handle<>) { next("suspend"); }
      void await_resume() { next("resume"); }
    };
    Initial initial_suspend() { return next("initial"), Initial{"initial"}; }
    std::suspend_always final_suspend() noexcept { return printf(" final"), std::suspend_always(); }
    void return_void() { next("return"); }
    void unhandled_exception() {
      printf(" unhandled");
      if (Rethrows)
        throw;
    }
  };
  std::coroutine_handle<> handle;
};
template <bool Waits, bool Rethrows> Result<Waits, Rethrows> steps(Param) {
  Loud local{"local"};
  next("body");
  co_await std::suspend_always();
  next("end");
}
template <bool Waits, bool Rethrows> static void testSteps() {
  for (last_step = 0; last_step != 11; ++last_step) {
    step = 0;
    try {
      std::coroutine_handle<> h = steps<Waits, Rethrows>("argument").handle;
      printf(" returned");
      try {
        while (!h.done())
          h.resume(), printf(" back");
      } catch (int) {
        printf(" caught");
      }
      printf(" %d", h.done()), h.destroy();
    } catch (int) {
      printf(" not returned");
    }
    puts("");
  }
}

// The return object is converted when the coroutine has ended, but before its promise is destroyed.
struct Eager {
  struct promise_type : Loud, std::suspend_never {
    int value = 1;
    promise_type() : Loud{"promise"} {}
    promise_type &get_return_object() { return *this; }
    std::suspend_never initial_suspend() { return {}; }
    std::suspend_never final_suspend() noexcept { return {}; }
    void return_value(int v) { value = v; }
    void unhandled_exception() {}
  };
  int value;
  Eager(promise_type &p) : value(p.value) { printf(" Eager"); }
};
Eager eager(int x) { co_return x; }

// The coroutine is gone before await_suspend returns; what the call needs is not in the frame.
struct Detached {
  struct promise_type : std::suspend_never {
    void *operator new(size_t size) { return malloc(size); }
    void operator delete(void *p, size_t size) { memset(p, 0x55, size), free(p); }
    Detached get_return_object() { return {}; }
    std::suspend_never initial_suspend() { return {}; }
    std::suspend_never final_suspend() noexcept { return {}; }
    void return_void() {}
    void unhandled_exception() {}
  };
};
struct Handle : Value {
  std::coroutine_handle<> handle;
  template <class T> Handle(std::coroutine_handle<T> h) : Value(11), handle(h) {}
};
struct Destroying : std::suspend_always {
  std::coroutine_handle<> await_suspend(const Handle &h) { return h.handle.destroy(), std::noop_coroutine(); }
};
Detached detached(Value) { co_await Destroying(); }

// No frame.
struct Failed {
  struct promise_type : std::suspend_never {
    static void *operator new(size_t, const std::nothrow_t &, int x) noexcept { return x ? malloc(1000) : nullptr; }
    static void *operator new(size_t size, int x) noexcept { return operator new(size, std::nothrow, x); }
    static void operator delete(void *p) { free(p); }
    static Failed get_return_object_on_allocation_failure() { return {-1}; }
    Failed get_return_object() { return {1}; }
    std::suspend_never initial_suspend() { return {}; }
    std::suspend_never final_suspend() noexcept { return {}; }
    void return_void() {}
    void unhandled_exception() {}
  };
  int value;
};
Failed failed(int) { co_return; }

// Objects that are in use at different times share a place in the frame, and those that no suspension meets have none.
struct Block {
  int x[100];
};
static int sum(const Block &b) { return b.x[0] + b.x[7] + b.x[99]; }
Task places(int n) {
  int total = 0;
  for (int i = 0; i != 2; ++i) {
    Block a{{n, i}}, b{{n + 1}};
    a.x[99] = co_await later(i), b.x[7] = 5;
    total += sum(a) + 10 * sum(b);
  }
  {
    Block c{{n + 2}};
    c.x[7] = co_await later(6);
    c = c;
    total += c.x[0] + c.x[7];
  }
  {
    Block unmet{{total}};
    total += sum(unmet);
  }
  Block *last = nullptr;
  if (Block d{{n + 3}}; n) {
    last = &d;
    co_await std::suspend_always();
    Block e{{8}};
    co_await std::suspend_always();
    total += sum(*last) + sum(e);
  }
  co_return total;
}

// Only await_suspend() gets the address of the object, and no exception leads past the suspension.
struct Quiet {
  struct promise_type {
    Quiet get_return_object() { return {std::coroutine_handle<promise_type>::from_promise(*this)}; }
    std::suspend_always initial_suspend() noexcept { return {}; }
    std::suspend_always final_suspend() noexcept { return {}; }
    void return_void() noexcept {}
    void unhandled_exception() noexcept {}
  };
  std::coroutine_handle<> handle;
};
static int *filled[2], num_filled;
struct Filled {
  int value;
  static bool await_ready() noexcept { return false; }
  void await_suspend(std::coroutine_handle<>) noexcept { filled[num_filled++] = &value; }
  static void await_resume() noexcept {}
};
static void show(int a, int b) noexcept { printf("filled %d %d\n", a, b); }
Quiet quiet() {
  Filled a;
  co_await a;
  Filled b;
  co_await b;
  show(*filled[0], *filled[1]);
}
__attribute__((noinline)) static void overwriteStack() {
  volatile char x[2000];
  for (int i = 0; i != 2000; ++i)
    x[i] = 0x55;
}

int main() {
  test("operands", [] { return operands(2); });
  test("conditions 0", [] { return conditions(0); });
  test("conditions 2", [] { return conditions(2); });
  test("partly made", partly_made);
  test("extended", extended);
  test("loops", [] { return loops(5); });
  test("over-aligned", over_aligned);
  test("other values", [] { return other_values(1.5 + 2i, 2.5); });
  test("handlers", [] { return handlers(false); });
  test("handlers, failing", [] { return handlers(true); });
  test("places", [] { return places(4); });
#ifdef __OPTIMIZE__
  if (frame_size > 3 * sizeof(Block))
    printf("%zu bytes\n", frame_size);
#endif
  test("nested", [] { return nested(Value(9)); });
  Object object;
  test("method", [&] { return object.method(2); });
  auto lambda = object.lambda(3L);
  test("lambda", [&] { return lambda(4); });
  testSteps<true, false>();
  testSteps<true, true>();
  testSteps<false, false>();
  testSteps<false, true>();
  detached(12);
  printf(" %d\n%d %d\n", eager(3).value, failed(0).value, failed(1).value);
  auto h = quiet().handle;
  for (int i = 0; h.resume(), !h.done(); ++i)
    *filled[i] = i + 1, overwriteStack();
  h.destroy();
}
