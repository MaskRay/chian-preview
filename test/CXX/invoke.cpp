// __builtin_invoke: std::invoke without its functions.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
namespace std { inline namespace v { template <class T> struct reference_wrapper { T *p; T &get() const { return *p; } }; } }
template <class T> T &&value() noexcept;
struct A {
  int data;
  A(int i) : data(i) {}
  int plus(int i) const noexcept { return data + i; }
  int lvalue() & { return 1; }
  int rvalue() && { return 2; }
  virtual int which() { return 3; }
  int operator()(int i) { return data * i; }
  static int of_class(int i) { return i + 100; }
};
struct B : A { B(int i) : A(i) {} int which() override { return 4; } };
struct Pointer { B *p; B &operator*() const { return *p; } };
int twice(int i) { return 2 * i; }
template <class F, class... T> auto call(F &&f, T &&...args) noexcept(noexcept(__builtin_invoke((F &&)f, (T &&)args...))) -> decltype(__builtin_invoke((F &&)f, (T &&)args...)) {
  return __builtin_invoke(static_cast<F &&>(f), static_cast<T &&>(args)...);
}
template <class... T> concept Callable = requires { __builtin_invoke(value<T>()...); };
static_assert(Callable<int (A::*)() &, A &> && !Callable<int (A::*)() &, A> && !Callable<int A::*, int> && !Callable<int A::*, A, int>);
static_assert(__is_same(decltype(__builtin_invoke(&A::data, value<A &>())), int &) && __is_same(decltype(__builtin_invoke(&A::data, value<const A *>())), const int &) && __is_same(decltype(__builtin_invoke(&A::data, value<A>())), int &&));
static_assert(noexcept(__builtin_invoke(&A::plus, value<A &>(), 1)) && !noexcept(__builtin_invoke(twice, 1)));
static_assert([] { struct { int i; } o{5}; __builtin_invoke(&decltype(o)::i, &o) += 2; return __builtin_invoke([](int i) { return i; }, o.i); }() == 7);
struct Incomplete;
static_assert(Callable<int Incomplete::*, Incomplete &> && Callable<int (Incomplete::*)(), Incomplete *>);
int main() {
  B b(7);
  std::reference_wrapper<B> r{&b};
  printf("%d %d %d %d\n", call(twice, 4), call(&twice, 5), call(b, 3), call([&](int i) { return i + b.data; }, 1));
  printf("%d %d %d %d\n", call(&A::plus, b, 1), call(&A::plus, &b, 2), call(&A::plus, r, 3), call(&A::plus, Pointer{&b}, 4));
  printf("%d %d %d %d\n", call(&A::which, b), call(&A::which, r), call(&A::lvalue, b), call(&A::rvalue, B(1)));
  call(&A::data, r) = 9;
  printf("%d %d %d\n", call(&B::data, b), call(&A::data, Pointer{&b}), __builtin_invoke(A::of_class, 1));
}
