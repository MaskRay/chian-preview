// CWG2867: the temporaries in the initializers of structured bindings live until all of them are initialized.
// RUN: lamvil++ -std=c++26 -fno-clang -O0 %s -o %t && %t | FileCheck %s --strict-whitespace
// RUN: lamvil++ -std=c++26 -fno-clang -O2 %s -o %t && %t | FileCheck %s --strict-whitespace
extern "C" int printf(const char *, ...);
namespace std {
template <class T> struct tuple_size;
template <decltype(sizeof(0)) I, class T> struct tuple_element;
}
struct T {
  int v;
  T(int v) : v(v) { printf("+%d ", v); }
  T(const T &o) : T(o.v + 100) {}
  ~T() { printf("-%d ", v); v = -1; }
};
struct View {
  const T *t;
  static inline int stop = -1;
  explicit operator bool() const { printf("bool%d ", t->v); return t->v; }
  template <int I> T get() const {
    if (stop == I)
      throw I;
    return T(t->v * 10 + I);
  }
};
struct Default {
  const T *t;
  template <int I> const T &get(const T &other = T(70 + I)) const { printf("get%d ", t->v + other.v); return *t; }
};
template <> struct std::tuple_size<View> { static constexpr int value = 2; };
template <decltype(sizeof(0)) I> struct std::tuple_element<I, View> { using type = T; };
template <> struct std::tuple_size<Default> { static constexpr int value = 2; };
template <decltype(sizeof(0)) I> struct std::tuple_element<I, Default> { using type = const T; };
View view(const T &t) { return {&t}; }
template <class X> void dependent() {
  auto &&[a, b] = view(X(2));
  printf("| %d ", b.v);
}
struct Number {
  int i;
  constexpr Number(int i) : i(i) {}
  constexpr ~Number() { i = -1; }
};
struct Numbers {
  const int *p;
  template <int I> constexpr int get() const { return *p + I; }
};
template <> struct std::tuple_size<Numbers> { static constexpr int value = 2; };
template <decltype(sizeof(0)) I> struct std::tuple_element<I, Numbers> { using type = int; };
constexpr Numbers numbers(const Number &n) { return {&n.i}; }
constexpr int constant() {
  int sum = 0;
  for (int i = 4; i < 6; ++i) {
    auto [a, b] = numbers(Number(i));
    sum = sum * 100 + a * 10 + b;
  }
  return sum;
}
static_assert(constant() == 4556);
int main() {
  // CHECK: +1 +10 +11 -1 | 10 -11 -10 1
  { auto [a, b] = view(T(1)); printf("| %d ", a.v); }
  printf("1\n");
  // CHECK-NEXT: +2 +20 +21 -2 | 21 -21 -20 2
  dependent<T>();
  printf("2\n");
  // The temporaries of default arguments, too.
  // CHECK-NEXT: +3 +70 get73 +71 get74 -71 -70 -3 | 3
  { auto [a, b] = Default{&static_cast<const T &>(T(3))}; printf("| "); }
  printf("3\n");
  // CHECK-NEXT: +4 +70 get74 +71 get75 -71 -70 | -4 4
  { T t(4); Default d{&t}; auto &[a, b] = d; printf("| "); }
  printf("4\n");
  // CHECK-NEXT: +5 -5 catch0 +5 +50 -50 -5 catch1 5
  for (View::stop = 0; View::stop < 2; ++View::stop)
    try {
      auto [a, b] = view(T(5));
    } catch (int i) {
      printf("catch%d ", i);
    }
  printf("5\n");
  // The condition is decided before get is called.
  // CHECK-NEXT: +6 bool6 +60 +61 -6 | 61 -61 -60 +0 bool0 +0 +1 -0 else -1 -0 6
  for (int i = 6; i >= 0; i -= 6)
    if (auto [a, b] = view(T(i)))
      printf("| %d ", b.v);
    else
      printf("else ");
  printf("6\n");
}
