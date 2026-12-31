// The type of a variable in the declarator of a lambda: that of the copy, but not in the parameters
// RUN: %S/Inputs/verify.py %s -std=c++23
// expected-no-diagnostics
template <class A, class B> constexpr bool is_same = false;
template <class A> constexpr bool is_same<A, A> = true;
void f() {
  int y;
  int &r = y;
  const int c = 1;
  // parameters: as around the lambda
  (void)[=](decltype((y)) p, decltype((r)) q) {
    static_assert(is_same<decltype(p), int &>);
    static_assert(is_same<decltype(q), int &>);
  };
  (void)[ y, r ](decltype((y)) p, decltype((r)) q) {
    static_assert(is_same<decltype(p), int &>);
    static_assert(is_same<decltype(q), int &>);
  };
  (void)[ y, r ](decltype((y)) p, decltype((r)) q) mutable {
    static_assert(is_same<decltype(p), int &>);
    static_assert(is_same<decltype(q), int &>);
  };
  (void)[&y](decltype((y)) p) { static_assert(is_same<decltype(p), int &>); };
  (void)[x = 1](decltype((x)) p) { static_assert(is_same<decltype(p), int &>); };
  (void)[x = 1](decltype((x)) p) mutable { static_assert(is_same<decltype(p), int &>); };
  // behind them
  static_assert(is_same<const int &, decltype([=] -> decltype((y)) { return y; }())>);
  static_assert(is_same<int &, decltype([=] mutable -> decltype((y)) { return y; }())>);
  static_assert(is_same<int &, decltype([&] -> decltype((y)) { return y; }())>);
  static_assert(is_same<const int &, decltype([y] -> decltype((y)) { return y; }())>);
  static_assert(noexcept([=] noexcept(is_same<const int &, decltype((y))>) {}()));
  static_assert(noexcept([=] mutable noexcept(is_same<int &, decltype((y))>) {}()));
  static_assert(noexcept([y] noexcept(is_same<const int &, decltype((y))>) {}()));
  static_assert(noexcept([y] mutable noexcept(is_same<int &, decltype((y))>) {}()));
  static_assert(noexcept([&] noexcept(is_same<int &, decltype((y))>) {}()));
  static_assert(noexcept([&, y] noexcept(is_same<const int &, decltype((y))>) {}()));
  static_assert(noexcept([=, &y] noexcept(is_same<int &, decltype((y))>) {}()));
  static_assert(noexcept([=] noexcept(is_same<const int &, decltype((r))>) {}()));
  static_assert(noexcept([=] noexcept(is_same<const int &, decltype((c))>) {}()));
  static_assert(noexcept([=] noexcept(is_same<int, decltype(y)>) {}()));
  (void)[=](int z) noexcept(is_same<int &, decltype((z))>){};
  static_assert(noexcept([=](int z) noexcept(is_same<int &, decltype((z))>) {}(1)));
  static_assert(noexcept([=]() noexcept(noexcept([=] noexcept(is_same<const int &, decltype((y))>) {}())) {}()));
}
// A function is captured by reference and does not become const.
template <class T> constexpr bool is_const_type = false;
template <class T> constexpr bool is_const_type<const T> = true;
int function();
void of_functions() {
  auto &x = function;
  auto a = [=]() -> auto && { return (x); };
  auto b = [x]() -> decltype((x)) { static_assert(!is_const_type<decltype(x)>); return x; };
  auto c = [=] { return [=] { return &x; }; };
  static_assert(is_same<int (&)(), decltype(a())> && is_same<int (&)(), decltype(b())> && is_same<int (*)(), decltype(c()())>);
}
