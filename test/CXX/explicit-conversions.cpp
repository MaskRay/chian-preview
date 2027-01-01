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

// [over.match.ref]: if a reference can bind to what a function gives, no other function is a candidate. If there is none,
// the functions compete as for a copy of the number ([dcl.init.ref]/5.4.1).
int one = 1;
const long number = 2;
struct Direct {
  operator int &&() const { return static_cast<int &&>(one); }
  operator double() { return 2; }
};
struct Value {
  operator long() const { return 1; }
  operator float() { return 2; }
};
struct Lvalue {
  operator int() const { return 1; }
  operator const long &() { return number; }
};
struct TwoLvalues {
  operator int &() const { return one; }
  operator const long &() { return number; }
};
typedef int Ints[1];
Ints array = {2};
struct Array {
  operator int *() const { return &one; }
  operator Ints &() { return array; }
};
struct Pointer {
  operator void *() const { return nullptr; }
  operator const long &() const { return number; }
};
int take(int &&i) { return i; }
long takeConst(const long &l) { return l; }

int main() {
  int i = Maybe();
  // CHECK: 1 A 7
  printf("%d %c %d\n", f(From()), char(From()), i);
  Date d = Month{2} / 29;
  // CHECK: 2 29
  printf("%d %d\n", d.m, d.d);
  int &&r = Direct();
  bool &&b = Pointer();
  // g++ prints 1 for all, clang 2 2 2 0 0.
  // CHECK: 1 1 1 1 1
  printf("%d %d %d %d %d\n", r, take(Direct()), static_cast<int &&>(Direct()), b, static_cast<bool &&>(Pointer()));
  Value value;
  Lvalue lvalue;
  TwoLvalues two_lvalues;
  long &&from_value = value;
  const long &const_from_value = value;
  const int &from_reference = Direct();
  const int &not_from_lvalue = lvalue;
  const int &from_lvalue = two_lvalues;
  int *&&pointer = Array();
  // clang prints 2 for all, and so does g++ except for 1 for `from_lvalue`.
  // CHECK: 1 1 1 1 1 1 1
  printf("%ld %ld %ld %d %d %d %d\n", from_value, const_from_value, takeConst(value), from_reference, not_from_lvalue, from_lvalue, *pointer);
}
