// The template parameters of a friend that a class declares can name private members of that class.
// RUN: %S/Inputs/compare.sh %s %t output
extern "C" int printf(const char *, ...);
template <bool, class T> struct Enable {};
template <class T> struct Enable<true, T> { using type = T; };
template <class T> constexpr bool is_int = false;
template <> constexpr bool is_int<int> = true;

// As in qfloat16 of Qt.
class Half {
  template <class T> using IfInt = typename Enable<is_int<T>, bool>::type;
  template <class T, IfInt<T> = true> friend int equal(const Half &, T) { return 1; }
  friend int equal(const Half &, const char *) { return 2; }
  friend int operator==(const Half &a, int b) { return equal(a, b); }
};
class Outer {
  using Number = int;
  template <class T> struct Box { using type = T; };
  class Inner {
    using Second = int;
    template <class T, Number N = 3, Second M = 4, class U = typename Box<T>::type> friend int sum(T t, Inner) { return t + N + M + sizeof(U); }
  };
public:
  static int f() { return sum(1, Inner()); }
};
template <class V> struct Around {
  class Nested {
    using Number = V;
    template <class T, Number N = 5> friend int get(T, Nested) { return N; }
  };
};
// The access is only that of the friend.
class Other {
  using Number = int;
  template <class T, Number N = 6> friend int number(T) { return N; }
};
template <class T, typename T::Number = 0> int find(int) { return 1; }
template <class T> int find(...) { return 2; }
int main() { printf("%d %d %d %d %d\n", equal(Half(), 1), equal(Half(), "a"), Half() == 1, Outer::f(), get(1, Around<int>::Nested())); printf("%d\n", find<Other>(0)); }
