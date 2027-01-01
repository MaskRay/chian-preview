// [expr.cond]/4: an operand is converted to the class of the other one even if that needs a copy constructor that is
// explicit or deleted. That is an error, and not a reason to convert both to int. clang accepts all of these.
// RUN: not lamvil -fno-clang -std=c++20 -ferror-limit=0 -c %s -o /dev/null 2>&1 | FileCheck %s --implicit-check-not=error:
struct X {
  explicit X(const X &);
  operator int() const;
};
struct XD : X {};
struct N {
  N(const N &) = delete;
  operator int() const;
};
struct Plain {
  operator int() const;
};
struct PlainD : Plain {};
template <class T> T &l();
template <class T> T p();
void f(bool b) {
  // A reference binds, and nothing is copied.
  b ? l<X>() : l<const X>();
  b ? l<XD>() : l<const X>();
  b ? l<N>() : l<const N>();
  // CHECK: :[[@LINE+1]]:{{.*}} error: no matching constructor for initialization of 'X'
  b ? p<const X>() : l<X>();
  // CHECK: :[[@LINE+1]]:{{.*}} error: no matching constructor for initialization of 'X'
  b ? l<XD>() : p<const X>();
  // CHECK: :[[@LINE+1]]:{{.*}} error: no matching constructor for initialization of 'X'
  b ? l<const XD>() : l<X>();
  // CHECK: :[[@LINE+1]]:{{.*}} error: call to deleted constructor of 'N'
  b ? p<const N>() : l<N>();
  // const Plain and Plain are different types, so that both become int.
  int &&i = b ? l<const PlainD>() : l<Plain>();
}
template <class T> constexpr bool has = requires(const T (*c)(), T &b) { true ? c() : b; };
static_assert(!has<X> && !has<N> && has<Plain>);
