// RUN: %S/Inputs/verify.py %s -std=c++20
struct Early {};
Early early() { co_return; } // expected-error {{std::coroutine_traits type was not found; include <coroutine>}}

#include <coroutine>
#include <typeinfo>
#include <vector>

template <class Promise> struct Task {
  using promise_type = Promise;
};
template <class P> struct Base {
  Task<P> get_return_object();
  std::suspend_always initial_suspend();
  std::suspend_always final_suspend() noexcept;
  void unhandled_exception();
};
struct Void : Base<Void> {
  void return_void();
};
template <class T> struct Give {
  bool await_ready() noexcept;
  void await_suspend(std::coroutine_handle<>) noexcept;
  T await_resume() noexcept;
};
Give<int> give;
struct Pinned {
  Pinned(const Pinned &) = delete;
};

namespace places {
Task<Void> in_default(int = co_await give) { co_return; } // expected-error {{'co_await' cannot be used outside a function}}
struct S {
  S() { co_return; }  // expected-error {{'co_return' cannot be used in a constructor}}
  ~S() { co_return; } // expected-error {{'co_return' cannot be used in a destructor}}
};
constexpr void f1() { co_return; }       // expected-error {{'co_return' cannot be used in a constexpr function}}
auto f2() { co_return; }                 // expected-error {{'co_return' cannot be used in a function with a deduced return type}}
Task<Void> f3(int, ...) { co_return; }   // expected-error {{'co_return' cannot be used in a varargs function}}
Task<Void> f4() {
  try {
    co_await give;
  } catch (...) {
    co_await give; // expected-error {{'co_await' cannot be used in the handler of a try block}}
  }
}
Task<Void> f5() {
  decltype(co_await give); // expected-error {{'co_await' cannot be used in an unevaluated context}}
  sizeof(co_await give);   // expected-error {{'co_await' cannot be used in an unevaluated context}}
  typeid(co_await give);   // expected-error {{'co_await' cannot be used in an unevaluated context}}
  sizeof([]() -> Task<Void> { co_await give; });
  co_return;
}
Task<Void> f6(int n) {
  int a[n];           // expected-error {{variable length arrays in a coroutine are not supported}}
  void *p = &&label;  // expected-error {{the GNU address of label extension is not allowed in coroutines}}
label:
  co_return;
}
Task<Void> f7() {
  co_await give;
  return {}; // expected-error {{return statement not allowed in coroutine; did you mean 'co_return'?}}
}
} // namespace places

namespace promises {
struct None {};
None f1() { co_return; } // expected-error {{has no member named 'promise_type'}}
struct Number {
  using promise_type = int;
};
Number f2() { co_return; } // expected-error {{is not a class}}
struct Later {
  struct promise_type;
};
Later f3() { co_return; } // expected-error {{is an incomplete type}}
struct NoHandler {
  Task<NoHandler> get_return_object();
  std::suspend_always initial_suspend(), final_suspend() noexcept;
  void return_void();
};
Task<NoHandler> f4() { co_return; } // expected-error {{is required to declare the member 'unhandled_exception()'}}
struct Both : Void {
  Task<Both> get_return_object();
  void return_value(int);
};
Task<Both> f5() { co_await give; } // expected-error {{declares both 'return_value' and 'return_void'}}
struct Value : Base<Value> {
  void return_value(int);
};
Task<Value> f6() { co_return; }         // expected-error {{no member named 'return_void'}}
Task<Void> f7() { co_yield 1; }         // expected-error {{no member named 'yield_value'}}
Task<Void> f8() { co_await 1; }         // expected-error {{member reference base type 'int' is not a structure or union}}
Task<Void> f9() { co_await Early(); }   // expected-error {{no member named 'await_ready' in 'Early'}}
struct Throws : Void {
  Task<Throws> get_return_object();
  std::suspend_always final_suspend();
};
Task<Throws> f10() { co_return; } // expected-error {{the expression 'co_await __promise.final_suspend()' is required to be non-throwing}}
struct ThrowsLater : Void {
  Task<ThrowsLater> get_return_object();
  struct Last : Give<int> {
    bool await_ready();
  };
  Last final_suspend() noexcept;
};
Task<ThrowsLater> f11() { co_return; } // expected-error {{the expression 'co_await __promise.final_suspend()' is required to be non-throwing}}
struct Suspends : Give<int> {
  int await_suspend(std::coroutine_handle<>); // expected-error {{return type of 'await_suspend' is required to be 'void' or 'bool' (have 'int')}}
};
Task<Void> f12() { co_await Suspends(); }
struct Fails : Void {
  Task<Fails> get_return_object();
  Task<Fails> get_return_object_on_allocation_failure(); // expected-error {{must be a static member function}}
};
Task<Fails> f13() { co_return; }
struct Places : Void {
  Task<Places> get_return_object();
  void *operator new(decltype(sizeof(0)), char *, char *);
};
Task<Places> f14(int) { co_return; } // expected-error {{is not usable with the function signature of 'f14'}}
Task<Void> f15(Pinned, Pinned &) { co_return; } // expected-error {{call to deleted constructor of 'Pinned'}}
} // namespace promises

// Nothing here is an error.
namespace valid {
template <class... Args> struct Count {
  template <class... Others> static constexpr bool same = false;
  template <int> static constexpr int more = sizeof...(Args);
};
template <> template <> constexpr bool Count<const int, char *>::same<const int, char *> = true;
struct Counted {};
template <class... Args> struct Counting : Base<Counting<Args...>> {
  Counted get_return_object();
  Give<Count<Args...>> yield_value(int);
  void return_void();
};
} // namespace valid
template <class... Args> struct std::coroutine_traits<valid::Counted, Args...> {
  using promise_type = valid::Counting<Args...>;
};
namespace valid {
// The types of the parameters keep const, also where only the parser asks for the type.
Counted f1(const int, char *p) {
  auto count = co_yield 0;
  using T = decltype(count);
  static_assert(T::same<const int, char *> && T::more<0> == 2);
}
template <class> struct S {
  static Counted f2(const int, char *) {
    auto count = co_yield 0;
    using T = decltype(count);
    static_assert(T::same<const int, char *>);
  }
  // The object is the first argument.
  Counted f3(int) const {
    auto count = co_yield 0;
    static_assert(decltype(count)::template more<0> == 2);
  }
  template <class U> static Counted f4(U, const int) {
    auto count = co_yield 0;
    static_assert(decltype(count)::template more<0> == 2);
  }
};
template struct S<int>;
template Counted S<int>::f4(char, const int);

Task<Void> f5() {
  auto v = co_await Give<std::vector<int>>();
  decltype(v)::value_type x = 1;
  using T = decltype(v);
  T::size_type(3);
  for (auto y : co_await Give<std::vector<int>>())
    x += y;
}

// operator co_await is found with the arguments of the template.
struct Wrapped {
  int value;
};
template <class T> Task<Void> f6(T t) { co_await t; }
Give<int> operator co_await(Wrapped);
template Task<Void> f6(Wrapped);
struct Transforms : Void {
  Task<Transforms> get_return_object();
  Give<int> await_transform(int);
};
Task<Transforms> f7() { int n = co_await 1 + co_await 2; }

struct Moves : Give<int> {
  std::coroutine_handle<Void> await_suspend(std::coroutine_handle<Void>) noexcept;
};
Task<Void> f8() { co_await Moves(); }
// Constant although the awaiter is not known, as they do not read it.
struct ReadyAtCompileTime {
  void await_suspend(std::coroutine_handle<>);
  consteval bool await_ready() const { return true; }
  consteval int await_resume() const { return 9; }
};
Task<Void> f11() { int n = co_await ReadyAtCompileTime(); }
struct Takes : Void {
  Takes(int &, S<int> &);
  Task<Takes> get_return_object();
  static Task<Takes> get_return_object_on_allocation_failure();
};
Task<Takes> f9(int, S<int>) { co_return; }
} // namespace valid

int main() { co_return; } // expected-error {{'co_return' cannot be used in the 'main' function}}
