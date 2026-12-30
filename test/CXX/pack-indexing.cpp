// RUN: env CXXFLAGS=-std=c++2c LAMVILFLAGS=-fnew-frontend %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
template <class T> struct Name;
template <> struct Name<int> {
  static constexpr char value = 'i';
};
template <> struct Name<char> {
  static constexpr char value = 'c';
};
template <> struct Name<long &> {
  static constexpr char value = 'l';
};
struct X {
  using type = char;
  int a;
  X(int a) : a(a) {}
};
template <class... T> char second() { return Name<T...[1]>::value; }
template <class... T> char member() { return Name<typename T...[0] ::type>::value; }
template <int N, class... T>
T... [N] convert(T...[N] x) {
  T...[N] y = x;
  return static_cast<T...[N]>(y);
} template <class... T>
     auto sum(T... t) {
  return t...[0] + t...[sizeof...(t) - 1] * 10;
}
template <class... T> decltype(auto) ref(T &&...t) { return (t...[1]); }
template <class... T> auto captured(T... t) {
  return [=] { return t...[1]; }() + [&] { return ++t...[0]; }();
}
template <auto... V> constexpr auto last = V...[sizeof...(V) - 1];
// A base, its initializer, and a destructor.
template <class... T> struct Derived : T...[0] {
  Derived() : T...[0](7) {}
  void destroy(T...[1] * p) { p->~T...[1](); }
};
template <int... I> struct Indices {};
// The index is of another pack than the one that it is for.
template <class... T, int... I> int all(Indices<I...>, T... t) { return (t...[I] + ... + 0) + (0 + ... + T...[I](1)); }
template <class A, class B> constexpr bool is_same = false;
template <class A> constexpr bool is_same<A, A> = true;
template <class... T> void types(T... t) {
  static_assert(is_same<decltype(t...[0]), T...[0]> && is_same<decltype((t...[0])), T...[0] &>);
}
// These differ only in the index.
template <class... T>
  requires(sizeof(T...[0]) == 1)
int overloaded(T...) {
  return 1;
}
template <class... T>
  requires(sizeof(T...[1]) == 1)
int overloaded(T...) {
  return 2;
}
// The pack in the base is expanded, the index in it is not.
template <class...> struct List {};
template <class T, class U> struct Pair {};
template <class T, class... U> struct Pairs : List<Name<U...[0]>, Pair<T, U>...> {};

int main() {
  int a = 1, b = 2;
  printf("%c %c %c %d %d\n", second<int, char>(), second<int, long &>(), member<X, int>(), convert<1, char, int>(5),
         sum(1, 2, 3));
  ref(a, b) = 9;
  printf("%d %d %d\n", b, captured(1, 7), last<1, 2, 5>);
  Derived<X, Name<int>> d;
  Name<int> n;
  d.destroy(&n);
  printf("%d %d\n", d.a, all(Indices<0, 2, 2>(), 1, 2, 3));
  types(1, 'c');
  printf("%d %d\n", overloaded('c', 1), overloaded(1, 'c'));
  Pairs<int, char, int> pairs;
}
