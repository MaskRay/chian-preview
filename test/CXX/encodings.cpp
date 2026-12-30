// The names of functions whose types have expressions that depend on template parameters.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);

void *operator new(unsigned long, void *p) noexcept { return p; }
namespace expressions {
namespace std {
template <bool, class T = void> struct enable_if {};
template <class T> struct enable_if<true, T> {
  typedef T type;
};
template <class T> struct is {
  static constexpr bool value = true;
  enum { n = 1 };
};
template <class T> T &&declval() noexcept;
template <class T, class U> constexpr bool same_v = __is_same(T, U);
} // namespace std
template <bool B, class T = void> using eif = typename std::enable_if<B, T>::type;
template <class...> struct And {
  static constexpr bool value = true;
};
template <class... C> using Req = eif<And<C...>::value>;
struct X {
  int v;
  X operator+(X) const { return *this; }
  int f(int) const { return 1; }
  template <class T> int g() const { return 2; }
};
enum E { e0, e1 };
constexpr int k = 3;
template <class T> typename std::enable_if<std::is<T>::value>::type a1(T) {}
template <class T> eif<std::is<T>::n == 1 && !(sizeof(T) > 100)> a2(T) {}
template <class T> auto a3(T t) -> decltype(t + t) { return t; }
template <class T> auto a4(const T &t, int i) -> decltype(t.f(i), t.v) { return 1; }
template <class T> auto a5(T *t) -> decltype(t->template g<T>()) { return 1; }
template <class T, int N> char (&a6(T (&)[N]))[N * 2 + 1];
template <class T, int N> int a7(T (&)[N], int (*)[(N < 5 ? N : 5) - 1] = nullptr) { return N; }
template <class T, class U> eif<!std::same_v<T, U>, int> a8(T, U) { return 0; }
template <class... T> eif<(sizeof...(T) > 1)> a9(T...) {}
template <class... T> eif<(std::is<T>::value && ...)> b1(T...) {}
template <class... T> eif<(... + sizeof(T)) != 0> b2(T...) {}
template <class T> auto b3(T t) -> decltype(static_cast<long>(t), T(t), (int)sizeof t, int()) { return 0; }
template <class T> auto b4(T t) -> decltype(std::declval<T>(), T{t}, void()) {}
template <class T> auto b5(T t) -> decltype(::new ((void *)0) T(t), *t, &t, -*t, t[0]) { return *t; }
template <class T> eif<__is_same(T, int) || noexcept(T()), E> b6(T) { return e0; }
template <class T> eif<T::e == e1> b7(T) {}
struct Y {
  static constexpr E e = e1;
  struct N {
    static constexpr int z = 3;
  };
};
template <class T> eif<T::N::z == k> b8(T) {}
template <class... C> Req<std::is<C>...> b9(C...) {}
template <class T> Req<std::is<T>, And<>> c1(T);
template <class T> eif<And<std::is<T>, And<>>::value> c1(T) {}
template <class T> auto c2(T t) -> decltype(a3(t)) { return t; }
template <class T, unsigned N> eif<(N > 1u) && true> c3(T (&)[N]) {}
template <class T> auto c4(T t) -> decltype(t = t, t++, --t, t += 1, t) { return t; }
struct F {
  template <class T> eif<std::is<T>::value> m(T) const {}
  template <class T, eif<sizeof(T) == 4, int> = 0> F(T) {}
  template <class T, class = eif<true>> F(T, T) {}
};
template <class T, eif<std::is<T>::value, int> = 0> void c5(T) {}
template <class T, class... A, typename std::enable_if<sizeof...(A) == 2, bool>::type = true> void c6(T, A...) {}
template <auto V> void c7() {}
template <class T, T V> void c8() {}
template <class T, T... V> void c9() {}
int run() {
  int arr[4];
  X x;
  a1(1);
  a2(1);
  a3(x);
  a4(x, 1);
  a5(&x);
  a7(arr);
  a8(1, 2L);
  a9(1, 2);
  b1(1, 'a');
  b2(1);
  b3(1);
  b4(1);
  b5(&arr[0]);
  b6(1);
  b7(Y());
  b8(Y());
  b9(1, 2);
  c1(1);
  c2(x);
  c3(arr);
  c4(1);
  F f(1);
  f.m(1);
  F(1, 1);
  c5(1);
  c6(1, 2, 3);
  c7<3>();
  c7<'a'>();
  c8<int, 1>();
  c9<int>();
  c9<int, 1, 2>();
  return 0;
}
} // namespace expressions

int main() { printf("expressions %d\n", expressions::run()); }
