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

// [expr.prim.id.unqual]/4: a captured name has the type of the member in each part of an unevaluated operand, also if
// nothing has captured it yet. For clang and GCC that is so only if the operand of decltype is the name itself.
#ifdef __lamvil__
struct Range {
  int *begin();
  const int *begin() const;
};
template <class T> void ofTemplate(T t, T &ref) {
  [=](auto x) {
    static_assert(__is_same(decltype(x ? t : ref), const T &));
    static_assert(__is_same(decltype(t), T));
    static_assert(!requires { t = x; });
  }(1);
}
void namesInOperands(bool b) {
  int i = 0, j = 1, &ref = i, a[2];
  static int s;
  const int k = 2;
  Range r;
  [=] {
    static_assert(__is_same(decltype((b ? i : j)), const int &));
    static_assert(__is_same(decltype(&i), const int *) && __is_same(decltype(&ref), const int *));
    static_assert(__is_same(decltype((a[0])), const int &) && __is_same(decltype(&k), const int *));
    static_assert(__is_same(decltype(&s), int *));
    // The names alone have the types of the declarations.
    static_assert(__is_same(decltype(i), int) && __is_same(decltype(ref), int &) && __is_same(decltype(a), int[2]));
    for (decltype(r.begin()) p = r.begin(); p;)
      p = nullptr;
    [&] { static_assert(__is_same(decltype(r.begin()), const int *)); }();
  }();
  [=]() mutable { static_assert(__is_same(decltype(&i), int *)); }();
  [&, j] { static_assert(__is_same(decltype(&i), int *) && __is_same(decltype(&j), const int *)); }();
  ofTemplate(1, i);
}
#endif
