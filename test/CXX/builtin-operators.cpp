// The operators of the language for classes that convert to numbers and pointers.
// RUN: %S/Inputs/compare.sh %s %t output
extern "C" int printf(const char *, ...);
// Templates and pointers: the other types say which operators there are.
namespace templates_and_pointers {
int last;
int array[] = {1, 2, 3};
struct Text {
  operator const char *() { last = 1; return "text"; }
  template <class T> operator T &() & { last = 2; static T value; return value; }
};
struct Index {
  template <class T> operator T() const { last = 3; return T(1); }
  explicit operator bool() const { return true; }
};
enum Color { red, green };
struct Null {
  operator decltype(nullptr)() const { last = 4; return nullptr; }
  operator float() const { last = 5; return 2.5f; }
};
void test() {
  Text t;
  printf("%d ", t == t), printf("%d ", last);
  Index i;
  printf("%d ", array[i]), printf("%d ", *(array + i)), printf("%d ", i == green), printf("%d ", last);
  Null n;
  printf("%d ", n < n), printf("%d\n", last);
}
} // namespace templates_and_pointers
struct V {
  float d[4];
  operator float *() {
    printf("m ");
    return d;
  }
  operator const float *() const {
    printf("c ");
    return d;
  }
};
struct I {
  int i;
  operator int() const { return i; }
};
struct Dbl {
  operator double() const { return 2.5; }
};
struct Sh {
  operator short() { return 7; }
};
struct R {
  int i;
  operator int &() { return i; }
};
struct Bl {
  operator bool() const { return true; }
};
struct E1 {
  explicit operator bool() const { return true; }
};
enum En { A = 3, B = 5 };
struct ToEn {
  operator En() const { return B; }
};
struct Big {
  long v;
  Big(int v) : v(v) {}
  operator long() const { return v; }
};
bool operator==(const Big &a, const Big &b) {
  printf("user ");
  return a.v == b.v;
}
struct F {
  int f;
  F(int f) : f(f) {}
};
int operator|(F a, F b) { return a.f * 100 + b.f; }
int operator|(En a, En b) { return 1000 + int(a) + b; }
struct Idx {
  operator unsigned() const { return 2; }
};
struct Fn {
  static int f(int x) { return x + 1; }
  typedef int (*P)(int);
  operator P() const { return f; }
};
struct M {
  int x, y;
};
struct MP {
  operator int M::*() const { return &M::y; }
};
struct PM {
  M *m;
  operator M *() const { return m; }
};
struct S2 {
  I a;
};
template <class T> struct Any {
  template <class U> operator U() const { return U(); }
  operator T() const { return T(4); }
};
struct Deleted {
  operator int() const { return 1; }
};
struct NP {
  operator decltype(nullptr)() const { return nullptr; }
};
// Two pointers to convert to: the one of the other operand's type is better.
struct Base {
  int i;
};
struct Derived : Base {};
struct Handle {
  Base *p;
  operator Base *() const { return p; }
};
template <class T> struct Typed : Handle {
  operator T *() const { return static_cast<T *>(p); }
};
// Only operators that exist take part, with the functions that the object can call.
namespace several_conversions {
int last;
template <class T> T from(int number, T value) { last = number; return value; }
int array[] = {1, 2, 3};
struct ToPointer { operator int() const { return from(1, 5); } operator int *() const { return from(2, array); } };
using Array = int[3];
struct ToReference { operator Array &() { last = 4; return array; } operator char() { return from(5, 'a'); } };
struct ByObject { operator double() const { return from(6, 1.5); } operator int() && { return from(7, 2); } };
struct Better { operator bool() const { return from(8, true); } operator float() { return from(9, 2.5f); } };
struct ToNull { operator decltype(nullptr)() const { return from(10, nullptr); } operator short() const { return from(11, 3); } };
struct ToEnum { enum E { e = 4 }; operator E() const { return from(12, e); } operator bool() const { return from(13, true); } };
struct Template { template <class T> operator T() const { return from(sizeof(T) == 8 ? 14 : 15, T(1)); } struct Z {}; operator Z() const { return {}; } };
void show(double value) { printf("%d:%g ", last, value); }
void run() {
  ToPointer p;
  show(-p), show(~p), show(*p), show(p % 3), show(array[1] << p);
  ToReference r;
  int i = 1;
  show(-r), show(i += r), show(r[1]);
  const ByObject c;
  show(1 << ByObject()), show(-c);
  Better b;
  show(-b), show(i += b), show(b * 2);
  ToNull n;
  show(n + 1L), show(n < 5);
  show(ToEnum() == ToEnum::e);
  Template t;
  show(array[t]), show(*(array + t));
  show(true ? b : ToEnum::e), show(false ? 1 : n), show(*(true ? p : array));
  delete[] new int[t];
  show(0);
  printf("\n");
}
} // namespace several_conversions

int main() {
  V v = {{1, 2, 3, 4}};
  const V cv = {{5, 6, 7, 8}};
  printf("%g %g %g %g\n", v[1], cv[2], *v, *cv);
  v[2] = 9;
  printf("%g %g\n", v.d[2], *(v + 2));
  printf("%d %d %d\n", v == v, v == cv, cv != 0);
  printf("%ld\n", (long)(&v[3] - v));
  printf("%ld\n", (long)(cv - cv.d));
  I i = {6};
  Dbl d;
  Sh s;
  printf("%d %g %g %d %d %d %d\n", i + 1, i * 1.5, d + 1, s << 2, -s, ~i, +s);
  printf("%g %d %d %d\n", d * d, i < d, i % 4, i && !i);
  printf("%zu %zu\n", sizeof(s + s), sizeof(i + 1L));
  R r = {4};
  r += 3;
  r++;
  ++r;
  r <<= 1;
  printf("%d %d\n", r.i, r--);
  int n = 5;
  n += i;
  n *= d;
  n -= s;
  printf("%d\n", n);
  Bl b;
  printf("%d %d %d\n", b + 1, b == true, !b);
  E1 e;
  printf("%d %d\n", !e, e || false);
  ToEn te;
  printf("%d %d %d\n", te == B, te + 1, te | A);
  Big x(3), y(3);
  printf("%d ", x == y);
  printf("%d %d\n", x<y, x + 1> y);
  printf("%d %d %d\n", F(1) | F(2), F(1) | 2, A | B);
  printf("%d\n", A | 8);
  int arr[] = {1, 2, 3};
  Idx ix;
  printf("%d %d %d\n", arr[ix], ix[arr], *(arr + ix));
  Fn fn;
  printf("%d %d %d\n", (*fn)(1), fn(2), fn == Fn::f);
  M m = {10, 20};
  PM pm = {&m};
  MP mp;
  printf("%d %d %d\n", pm->*&M::x, pm->*mp, 0);
  printf("%d %d\n", mp == &M::y, pm == &m);
  NP np;
  printf("%d\n", np == nullptr);
  const char *str = "abc";
  printf("%c\n", str[ix]);
  float *fp = v.d;
  printf("%d %d\n", fp == v, v.d + 1 > v);
  printf("%d\n", i ? 1 : 2);
  Derived derived[2];
  const Derived *const second = derived + 1;
  Typed<Derived> typed = {{derived + 1}};
  printf("%d %d %d %d %d\n", typed == second, second == typed, typed != derived, typed < second,
         typed == static_cast<const Base *>(second));
  several_conversions::run();
  templates_and_pointers::test();
}
