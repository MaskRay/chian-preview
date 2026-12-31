// Templates of functions and classes: deduction, partial specializations, packs, members.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
namespace a1 {
template <class T> struct Box {
  T value;
  Box(T v) : value(v) {}
  T get() const { return value; }
  void set(T v);
  static int count;
  struct Inner { T a, b; T sum() { return a + b; } };
};
template <class T> void Box<T>::set(T v) { value = v; ++count; }
template <class U> int Box<U>::count = 3;
template <class T, int N = 4> struct Arr {
  T data[N];
  T &operator[](int i) { return data[i]; }
  int size() const { return N; }
};
template <class A, class B = A> struct Pair { A first; B second; };
int run() {
  Box<int> b(5);
  b.set(7);
  Box<double> d(2.5);
  d.set(3.5);
  d.set(4.5);
  printf("%d %g %d %d\n", b.get(), d.get(), Box<int>::count, Box<double>::count);
  Box<int>::Inner in = {1, 2};
  printf("%d\n", in.sum());
  Arr<int> a;
  Arr<char, 9> c;
  a[2] = 8;
  printf("%d %d %d %d\n", a[2], a.size(), c.size(), (int)sizeof(c));
  Pair<Box<int>> p = {b, b};
  Pair<int, Box<Box<int>>> q = {1, Box<Box<int>>(b)};
  printf("%d %d\n", p.second.get(), q.second.get().get());
  return 0;
}
}
namespace a2 {
template <class T> T max(T a, T b) { return a < b ? b : a; }
template <class T> T max(T a, T b, T c) { return max(max(a, b), c); }
template <class T, int N> int length(T (&)[N]) { return N; }
template <class T> const char *kind(T) { return "value"; }
template <class T> const char *kind(T *) { return "pointer"; }
template <class T> const char *kind(const T *) { return "const pointer"; }
const char *kind(int) { return "int"; }
template <class To, class From> To cast(From f) { return static_cast<To>(f); }
template <class T> struct remove_ref { typedef T type; };
template <class T> struct remove_ref<T &> { typedef T type; };
template <class T> struct remove_ref<T &&> { typedef T type; };
template <class T> typename remove_ref<T>::type &&move(T &&t) { return static_cast<typename remove_ref<T>::type &&>(t); }
template <class T, class U> struct same { enum { value = 0 }; };
template <class T> struct same<T, T> { enum { value = 1 }; };
struct M {
  int x;
  M(int x) : x(x) {}
  M(const M &m) : x(m.x) { printf("copy\n"); }
  M(M &&m) : x(m.x) { m.x = 0; printf("move\n"); }
  template <class T> int add(T t) { return x + t; }
};
template <class T> void swap(T &a, T &b) { T t = move(a); a = b; b = t; }
int run() {
  int a[7];
  const int *p = a;
  printf("%d %g %d\n", max(3, 4), max(1.5, 0.5), max(1, 9, 3));
  printf("%d\n", length(a));
  printf("%s %s %s %s\n", kind(1), kind(1.0), kind(a), kind(p));
  printf("%d\n", cast<int>(3.7));
  M m(4), n = move(m);
  printf("%d %d %d\n", m.x, n.x, n.add(5));
  int x = 1, y = 2;
  swap(x, y);
  printf("%d %d %d %d\n", x, y, same<int, int>::value, same<int, char>::value);
  int (*f)(int, int) = max;
  printf("%d\n", f(5, 6) + max<int>(1, 'c'));
  return 0;
}
}
namespace a3 {
template <class... Ts> struct Count { static const int value = sizeof...(Ts); };
template <class T> T sum(T t) { return t; }
template <class T, class... Ts> T sum(T t, Ts... ts) { return t + sum(ts...); }
template <class... Ts> int fold(Ts... ts) { return (ts + ... + 100); }
template <class... Ts> bool all(Ts... ts) { return (... && ts); }
template <class F, class... A> int call(F f, A &&...a) { return f(static_cast<A &&>(a)...); }
template <int... I> struct Seq {};
template <int... I> int total(Seq<I...>) { int r = 0; ((r += I), ...); return r; }
template <class... B> struct D : B... { D() {} };
struct X { int x = 1; }; struct Y { int y = 2; };
int three(int a, int b, int c) { return a * 100 + b * 10 + c; }
int run() {
  printf("%d %d\n", Count<>::value, Count<int, char, long>::value);
  printf("%d %d %d %d\n", sum(1, 2, 3), fold(1, 2), fold(), all(true, false));
  printf("%d %d\n", call(three, 1, 2, 3), total(Seq<4, 5, 6>()));
  D<X, Y> d;
  printf("%d\n", d.x + d.y);
  return 0;
}
}
namespace b2 {
template <int... I> struct Seq {};
template <int I> int total(Seq<I>) { return I; }
int run() { return total(Seq<4>()); }
}
namespace b3 {
template <class... Ts> int fold(Ts... ts) { return (ts + ... + 100); }
int run() { return fold(1, 2) != 103; }
}
namespace d1 {
template <class T> struct is_i { enum { value = 1 }; };
template <class T, bool B = is_i<T>::value, bool E = __is_enum(T)> struct sel;
int run() { return 0; }
}
namespace d2 {
template <class T> struct is_i { enum { value = 1 }; };
template <class T, bool B = is_i<T>::value> struct sel { enum { v = 3 }; };
template <class T, bool> struct R { };
template <class T> struct Q : R<T, is_i<T>::value> { };
int run() { sel<int> s; Q<int> q; return s.v - 3; }
}
namespace d4 {
namespace std {
template <typename> struct help { using type = int; };
template <class T> struct is_i : public help<T>::type { };
template <class T, bool B = is_i<T>::value> class sel;
}
int run() { return 0; }
}
namespace e1 {
struct Sel {
  template <typename...> struct List {};
  template <typename T, typename... U> struct List<T, U...> : List<U...> { static constexpr unsigned long size = sizeof(T); };
  template <unsigned long N, typename T, bool = (N <= T::size)> struct select;
  template <unsigned long N, typename T, typename... U> struct select<N, List<T, U...>, true> { using type = T; };
  template <unsigned long N, typename T, typename... U> struct select<N, List<T, U...>, false> : select<N, List<U...>> {};
};
template <class T> struct Make : Sel {
  using Ints = List<unsigned char, unsigned short, unsigned int, unsigned long>;
  using type = typename select<sizeof(T), Ints>::type;
};
enum E : short {};
int run() {
  printf("%d %d\n", (int)Sel::List<char, int>::size, (int)Sel::List<int>::size);
  printf("%d\n", (int)sizeof(Sel::select<1, Sel::List<char>>::type));
  printf("%d\n", (int)sizeof(Sel::select<2, Sel::List<char, short>>::type));
  printf("%d\n", (int)sizeof(Make<E>::type));
  printf("%d\n", (int)sizeof(Make<long>::type));
  return 0;
}
}
namespace f1 {
struct tt { typedef int type; };
template <class T> struct E { typedef T type; };
template <class T, class U> struct Pr { typedef typename E<T>::type type; };
template <class A, class B, class C = typename E<A>::type> struct P3 { typedef typename E<typename Pr<A, B>::type>::type type; };
template <class A, class B, class C, class D = typename P3<A, B>::type> struct P4 { };
template <class, class> struct Join;
template <template <class...> class L, class... R> struct Join<L<R...>, L<>> { typedef L<R...> type; };
template <template <class...> class L, class... R, class H, class... T> struct Join<L<R...>, L<H, T...>> { typedef typename Join<L<R..., H>, L<T...>>::type type; };
template <class...> struct Many {};
Many<int, char> joined = Join<Many<int>, Many<char>>::type();
// To read each argument twice would need 2^24 times as long.
template <class> struct Nest {};
Nest<Nest<Nest<Nest<Nest<Nest<Nest<Nest<Nest<Nest<Nest<Nest<Nest<Nest<Nest<Nest<Nest<Nest<Nest<Nest<Nest<Nest<Nest<Nest<int>>>>>>>>>>>>>>>>>>>>>>>> nested;
// Function types, which would be read a dozen times each.
Nest<void(Nest<void(Nest<void(Nest<void(Nest<void(Nest<void(Nest<void(Nest<void(Nest<void(Nest<void(int)>)>)>)>)>)>)>)>)>)> *functions;
// The same for one that is read as a type and as an expression in turns.
template <int N> struct Value { static constexpr int v = N; };
static_assert(Value<Value<Value<Value<Value<Value<Value<Value<Value<Value<Value<Value<Value<Value<Value<Value<Value<Value<Value<Value<Value<Value<Value<Value<0>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v>::v == 0);
int run() { P4<int, char, long> p; (void)p; return 0; }
}
int main() { printf("%d %d %d %d %d %d %d %d %d %d\n", a1::run(), a2::run(), a3::run(), b2::run(), b3::run(), d1::run(), d2::run(), d4::run(), e1::run(), f1::run()); }
