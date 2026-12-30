// RUN: %S/Inputs/verify.py %s -std=c++20
// Valid code that was refused: specializations of members and synthesized comparisons. expected-no-diagnostics
namespace std {
struct partial_ordering;
struct strong_ordering {
  signed char v;
  static const strong_ordering equal, less, greater, equivalent;
  operator partial_ordering() const;
  friend constexpr bool operator==(strong_ordering a, int) { return a.v == 0; }
  friend constexpr bool operator<(strong_ordering a, int) { return a.v < 0; }
};
inline constexpr strong_ordering strong_ordering::equal{0}, strong_ordering::equivalent{0},
    strong_ordering::less{-1}, strong_ordering::greater{1};
struct partial_ordering {
  signed char v;
  static const partial_ordering equivalent, less, greater, unordered;
  friend constexpr bool operator==(partial_ordering a, int) { return a.v == 0; }
  friend constexpr bool operator<(partial_ordering a, int) { return a.v < 0; }
};
inline constexpr partial_ordering partial_ordering::equivalent{0}, partial_ordering::less{-1},
    partial_ordering::greater{1}, partial_ordering::unordered{2};
} // namespace std
namespace a {
struct A {
  friend auto operator<=>(const A &, const A &) = default;
  bool operator==(const A &) const = default;
};
struct B {
  bool operator==(const B &) const;
  bool operator<(const B &) const;
};
template <typename T> struct Cmp : T {
  std::strong_ordering operator<=>(const Cmp &) const = default;
};
template <class... T> void use(T...);
void f() { use(Cmp<A>() <=> Cmp<A>(), Cmp<B>() <=> Cmp<B>()); }
} // namespace a
namespace b {
template <int I>
concept C = I > 3;
template <int I>
concept D = I < 8;
template <int I> struct A {
  constexpr static int f() { return 0; }
  constexpr static int f()
    requires C<I> && D<I>
  {
    return 1;
  }
  constexpr static int f()
    requires C<I>
  {
    return 2;
  }
};
template <> constexpr int A<2>::f() { return 3; }
template <> constexpr int A<4>::f() { return 4; }
template <> constexpr int A<8>::f() { return 5; }
static_assert(A<3>::f() == 0);
static_assert(A<5>::f() == 1);
static_assert(A<9>::f() == 2);
static_assert(A<2>::f() == 3);
static_assert(A<4>::f() == 4);
static_assert(A<8>::f() == 5);
} // namespace b
namespace c {
template <class T>
concept C = sizeof(T) == 2;
template <typename T> struct A {
  template <typename U>
  void f(U)
    requires C<U>;
  void g()
    requires C<T>;
  template <typename U>
  void h(U)
    requires C<T>;
};
template <>
template <typename U>
void A<short>::f(U)
  requires C<U>
{}
template <>
template <typename U>
void A<short>::h(U)
  requires C<short>
{}
void u() {
  A<short>().h(1);
  A<short>().f(short(1));
}
} // namespace c
namespace d {
template <class T> struct X0 {
  template <class U> struct Inner0;
  template <class U> struct Inner0<U *> {
    static const unsigned value = 1;
  };
};
template <class T> template <class U> struct X0<T>::Inner0 {
  static const unsigned value = 0;
};
template <> template <typename Z> struct X0<float>::Inner0<Z *> {
  static const unsigned value = 3;
};
static_assert(X0<int>::Inner0<int *>::value == 1);
static_assert(X0<float>::Inner0<int *>::value == 3);
static_assert(X0<float>::Inner0<int>::value == 0);
} // namespace d
namespace e {
template <class T> struct A {
  enum B { x };
  template <class U, B V> void f();
  template <class U, B V> void g() {}
};
template <> template <class U, A<int>::B V> void A<int>::f() {}
template <> template <class U, A<int>::B V> void A<int>::g() {}
} // namespace e
namespace f {
template <bool> struct A {};
template <typename, typename = A<true>> struct B;
template <typename T, bool N> struct B<T, A<N>> {};
template <typename T> struct B<T, A<T::value>> {};
struct C {
  static const bool value = true;
};
B<C> b;
B<int> bi;
} // namespace f
namespace g {
template <auto... f> struct Path {
  constexpr Path() {}
};
template <auto> struct UF {
  static constexpr bool is_path = false;
};
template <auto... fields, const Path<fields...> *path> struct UF<path> {
  static constexpr bool is_path = true;
  static constexpr int n = sizeof...(fields);
};
inline constexpr Path<1, 2, 3> pp;
static_assert(UF<&pp>::is_path);
static_assert(UF<&pp>::n == 3);
static_assert(!UF<3>::is_path);
} // namespace g
namespace h {
template <class T> struct B {
  constexpr void foo(const T &) { bar(1); }
  virtual constexpr void bar(unsigned) = 0;
};
template <class T> struct D : B<T> {
  constexpr void bar(unsigned) override {}
};
void t() {
  D<int> d;
  d.foo(3);
}
} // namespace h
namespace i {
struct Y {
  template <typename T> union X0;
  template <typename T> friend union X0;
  union X1;
  friend union X1;
};
} // namespace i
