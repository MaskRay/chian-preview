// Special members in and from templates.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);

namespace defaulted {
struct D {};
template <class T> struct E : D {};
template <class T> struct T1 {
  E<T> e;
  constexpr T1() : e() {}
};
template <class T> struct I {
  T1<T> t;
  I() = default;
  I(int *) {}
};
template <class T> struct J : I<T> {
  using I<T>::I;
  J(J &&) = default;
};
template <class T> struct U {
  J<T> t;
  U() noexcept : t() {}
};
int run() {
  U<int> j;
  return 0;
}
} // namespace defaulted

namespace from_template {
struct T {
  template <bool B = true, int = true> constexpr T() {}
};
struct I {
  T t;
  I() = default;
};
struct J : I {
  using I::I;
  J(J &&) = default;
};
I i;
J j;
int run() { return 0; }
} // namespace from_template

namespace inherited {
struct I {
  int v;
  I() : v(3) {}
  I(int *) {}
};
struct J : I {
  using I::I;
  J(J &&) = default;
};
struct K : I {
  using I::I;
  K(int) {}
};
int run() {
  J j;
  K k;
  return j.v + k.v - 6;
}
} // namespace inherited

namespace assignments {
struct Sz {
  unsigned long n;
  Sz() : n(0) {}
};
struct S0 {
  unsigned long n;
};
struct S1 {
  unsigned long n = 0;
};
struct H : Sz {
  H *a;
  void i() {
    a = this;
    Sz::operator=(Sz());
  }
};
struct H0 : S0 {
  void i() { S0::operator=(S0()); }
};
struct H1 : S1 {
  void i() { S1::operator=(S1()); }
};
template <class T> struct L : S0 {
  void i() { S0::operator=(S0()); }
};
template <class T> struct L1 : S1 {
  void i() { this->S1::operator=(S1()); }
};
int run() {
  H h;
  h.i();
  H0 h0;
  h0.i();
  H1 h1;
  h1.i();
  L<int> l;
  l.i();
  L1<int> l1;
  l1.i();
  return h.n + h0.n + h1.n + l.n + l1.n;
}
} // namespace assignments

namespace outside {
namespace std {
template <class C, class T> struct sb {
  sb(int);
  sb &operator=(const sb &);

protected:
  sb(const sb &);
  sb &swap(sb &);

public:
  ~sb();
  int v;
};
template <class C, class T> std::sb<C, T>::sb(const sb &) = default;
template <class C, class T> std::sb<C, T> &std::sb<C, T>::operator=(const sb &) = default;
template <class C, class T> sb<C, T>::sb(int i) : v(i) {}
template <class C, class T> std::sb<C, T>::~sb() {}
} // namespace std
template <class T, unsigned w, bool = w<static_cast<unsigned>(sizeof(T) * 8)> struct Shift {
  static constexpr T value = 0;
};
template <class T, unsigned w> struct Shift<T, w, true> {
  static constexpr T value = T(1) << w;
};
struct D : std::sb<char, int> {
  D() : sb(3) {}
  D(const D &d) : sb(d) {}
};
int run() {
  D a, b(a);
  a = b;
  return b.v - 3 + Shift<int, 40>::value + (Shift<int, 4>::value != 16);
}
} // namespace outside

namespace bases {
struct A {
  int v = 1;
};
struct N : A {};
template <class T> struct TB {
  T t;
};
template <class T> struct TN : A, TB<T> {};
struct H {
  bool eq(const TB<long> &a, const TB<long> &b) const { return a.t == b.t; }
  bool f(TN<long> *p, TN<long> *q) const { return p && this->eq(*p, *q); }
};
int run() {
  TN<long> a, b;
  a.t = b.t = 1;
  H h;
  return !h.f(&a, &b);
}
} // namespace bases

namespace declared {
template <class T> struct A {
  static int x, y[3];
};
template <class T> int A<T>::x = 5;
template <class T> int A<T>::y[3];
// No definitions. Other files have them.
template <> int A<char>::x;
template <> int A<char>::y[3];
template <> int A<short>::x = 7;
int run() { return A<int>::x + A<int>::y[1] + A<short>::x; }
} // namespace declared

namespace class_packs {
// The pack of the class is known where the member template is not.
template <class... E> struct T {
  int chosen;
  template <bool B = true> T(const E &...) : chosen(1) {}
  template <class... U> T(U &&...) : chosen(2) {}
  template <class U> int count(U, E...) { return sizeof...(E); }
};
int run() {
  const long x = 1;
  long y = 2;
  return T<long>(x).chosen * 100 + T<long>(y).chosen * 10 + T<long, int>(x, 1).count('a', 2, 3);
}
} // namespace class_packs

namespace derived {
// A conversion to a base needs the definition of the class.
struct B {
  int b = 3;
  virtual ~B() {}
};
template <class T> struct D : B {
  T t;
  D() { b = 4; }
};
template <class T> D<T> *make(T);
template <class T> D<T> &ref(T);
int choose(B *) { return 1; }
int choose(void *) { return 2; }
int bind(B &) { return 1; }
int bind(...) { return 2; }
int run() {
  B *p = make(1L);
  B &r = ref('c');
  p = make(1U);
  p = p ? p : make(short(1));
  if (p == make(1ULL))
    return 0;
  return static_cast<B *>(make(1.5))->b * 1000 + choose(make('a')) * 100 + bind(ref(1.5f)) * 10 + r.b;
}
template <class T> D<T> *make(T) {
  static D<T> d;
  return &d;
}
template <class T> D<T> &ref(T) { return *make(T()); }
} // namespace derived

// Other files call its constructor for whole objects.
template <class T> struct Instance {
  T t;
  Instance(T t) : t(t) {}
};
template struct Instance<int>;

// The type of a variable that a lambda initializes is not known while the function is parsed, nor is a scope that has a
// class of the function. A type or a template in angle brackets still says that the name behind it is a template.
namespace closure_members {
template <class... T> struct List { static const int size = sizeof...(T); };
template <class F> struct Holder {
  template <template <class...> class X> using types = X<int, long>;
  template <int N> static int get() { return N; }
  static const int count = 1;
  template <class T> using add = Holder<T>;
};
struct Wrap {
  template <class F> friend Holder<F> operator|(Wrap, F) { return {}; }
};
int run() {
  auto h = Wrap() | [] { return 1; };
  decltype(h)::types<List> list;
  static_assert(decltype(h)::types<List>::size == 2, "");
  struct Local {};
  Holder<int>::add<Local>::types<List> local;
  struct Derived : Holder<int>::add<Local>::add<Local> {};
  static_assert(decltype(local)::size == 2 && Derived::count == 1, "");
  return list.size * 100 + decltype(h)::get<3>() * 10 + (decltype(h)::count < 2);
}
} // namespace closure_members

// A member template names through the class a member that a using-declaration has from a dependent base, as Eigen's
// MatrixBase does.
namespace using_of_dependent_base {
template <class S, int N> struct Matrix { static const int n = N; };
struct Float { typedef float S; };
template <class D> struct Dense { enum { Rows = 3 }; };
template <class D> struct Base : Dense<D> {
  typedef Dense<D> Own;
  using Own::Rows;
  template <class O> struct Cross { typedef Matrix<typename O::S, Base::Rows> type; };
  int run() { return Cross<Float>::type::n * 10 + Rows; }
};
} // namespace using_of_dependent_base

int main() {
  printf("using_of_dependent_base %d\n", using_of_dependent_base::Base<int>().run());
  printf("closure_members %d\n", closure_members::run());
  printf("defaulted %d\n", defaulted::run());
  printf("from_template %d\n", from_template::run());
  printf("inherited %d\n", inherited::run());
  printf("assignments %d\n", assignments::run());
  printf("outside %d\n", outside::run());
  printf("bases %d\n", bases::run());
  printf("declared %d\n", declared::run());
  printf("class_packs %d\n", class_packs::run());
  printf("derived %d\n", derived::run());
}
