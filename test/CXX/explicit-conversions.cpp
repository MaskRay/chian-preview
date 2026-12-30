// What cannot be chosen must not be instantiated, and a friend belongs to all classes that declare it.
// RUN: lamvil -fno-clang %s -o %t && %t | FileCheck %s
extern "C" int printf(const char *, ...);
template <class T> struct Bits {
  static_assert(sizeof(T) == 1, "an error that is no substitution failure");
  static constexpr int n = 1;
};
template <bool B> struct If {};
template <> struct If<true> {
  using type = void;
};
struct From {
  template <class T, class = typename If<(Bits<T>::n > 0)>::type> explicit operator T() const { return T(65); }
};
struct Maybe {
  template <class T> explicit(sizeof(T) == 1) operator T() const { return T(7); }
};
int f(int) { return 0; }
int f(From) { return 1; }

struct Date;
struct Day {
  friend Date operator/(const struct Month &, int);
};
struct Month {
  int m;
  friend Date operator/(const Month &, int);
};
struct Date {
  int m, d;
  friend Date operator/(const Month &a, int d) { return {a.m, d}; }
};

int main() {
  int i = Maybe();
  // CHECK: 1 A 7
  printf("%d %c %d\n", f(From()), char(From()), i);
  Date d = Month{2} / 29;
  // CHECK: 2 29
  printf("%d %d\n", d.m, d.d);
}
