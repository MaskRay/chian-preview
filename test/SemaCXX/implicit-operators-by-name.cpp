// The implicit operator= and operator== of a class, named without an object
// RUN: %S/Inputs/verify.py %s -std=c++20
namespace std {
struct strong_ordering {
  int n;
  static const strong_ordering less, equal, greater;
  friend constexpr bool operator==(strong_ordering a, int) { return a.n == 0; }
  friend constexpr bool operator!=(strong_ordering a, int) { return a.n != 0; }
};
constexpr strong_ordering strong_ordering::less{-1}, strong_ordering::equal{0}, strong_ordering::greater{1};
} // namespace std

struct Base {
  int i = 1;
  constexpr Base &operator=(const Base &b) {
    i = b.i + 100;
    return *this;
  }
  constexpr Base &operator=(int n) {
    i = n;
    return *this;
  }
};
// That of the class hides those of the base.
struct Derived : Base {
  int j = 2;
  constexpr Derived &set(const Derived &d) { return operator=(d); }
};
template <class T> struct Template : Base {
  T j = 2;
  constexpr Template &set(const Template &d) {
    return [&]() -> Template & { return operator=(d); }();
  }
};
struct Imports : Base {
  using Base::operator=;
  int j = 2;
  constexpr Imports &set(const Imports &d) {
    operator=(5);
    return operator=(d);
  }
  constexpr int number() { return operator=(6).i; }
};
struct Overloads {
  int j = 2;
  constexpr Overloads &operator=(int n) {
    j = n;
    return *this;
  }
  constexpr Overloads &operator=(const Overloads &) = default;
  constexpr Overloads &set(const Overloads &o) {
    operator=(3);
    return operator=(o);
  }
};
struct Outer {
  struct Inner {
    int j = 2;
    constexpr Inner &set(const Inner &o) { return operator=(o); }
  };
};
template <class T> constexpr int copied() {
  T a, b;
  b.j = 7;
  return a.set(b).j;
}
static_assert(copied<Derived>() == 7 && copied<Template<int>>() == 7 && copied<Imports>() == 7);
static_assert(copied<Overloads>() == 7 && copied<Outer::Inner>() == 7 && Imports().number() == 6);
constexpr int part() {
  Derived a, b;
  return a.set(b).i;
}
static_assert(part() == 101);

struct Order {
  int a;
  auto operator<=>(const Order &) const = default;
  constexpr bool same(const Order &o) const { return operator==(o); }
};
template <class T> struct OrderTemplate : Order {
  T b;
  auto operator<=>(const OrderTemplate &) const = default;
  constexpr bool same(const OrderTemplate &o) const { return operator==(o); }
};
struct Inherits : Order {
  int c;
  constexpr bool same(const Inherits &o) const { return operator==(o); }
};
struct Declares {
  int d;
  auto operator<=>(const Declares &) const = default;
  constexpr bool operator==(const Declares &o) const { return d % 2 == o.d % 2; }
  constexpr bool same(const Declares &o) const { return operator==(o); }
};
static_assert(Order{1}.same({1}) && !Order{1}.same({2}));
static_assert(OrderTemplate<int>{{1}, 2}.same({{1}, 2}) && !OrderTemplate<int>{{1}, 2}.same({{1}, 3}));
static_assert(Inherits{{1}, 2}.same({{1}, 3}) && Declares{1}.same({3}));

struct None {
  int t;
  bool g(const None &o) { return operator==(o); } // expected-error {{use of undeclared}}
  void h() { operator=("a"); } // expected-error {{for call to 'operator='}}
};
struct Const {
  const int t;
  void h(const Const &d) { operator=(d); } // expected-error {{deleted}}
};
void outside() {
  operator=(1); // expected-error {{use of undeclared}}
}

// A using-declaration names the implicit operators, too.
namespace using_declarations {
struct B {
  int i = 1;
  constexpr B &operator=(int n) {
    i = n;
    return *this;
  }
  template <class T> constexpr B &operator=(const T &) {
    i = -1;
    return *this;
  }
};
struct D : B {
  using B::operator=;
};
template <class T> struct InTemplate : B {
  using B::operator=;
  constexpr InTemplate &set(const B &b) {
    operator=(b);
    return *this;
  }
};
constexpr B from(int i) {
  B b;
  b = i;
  return b;
}
constexpr int assign(int i) {
  D d;
  d = from(i);
  return d.i;
}
static_assert(assign(5) == 5 && InTemplate<int>().set(from(6)).i == 6);
struct Ordered {
  int i;
  auto operator<=>(const Ordered &) const = default;
};
struct Import : Ordered {
  using Ordered::operator<=>;
  constexpr bool equals(const Import &o) const { return operator==(o); }
};
static_assert(Import{{1}}.equals({{1}}) && !Import{{1}}.equals({{2}}));
} // namespace using_declarations

// An operator<=> that is no defaulted one hides only that of the base.
namespace hidden_order {
struct Base {
  int i;
  auto operator<=>(const Base &) const = default;
};
struct Derived : Base {
  int operator<=>(const Derived &) const;
  constexpr bool equals(const Base &o) const { return operator==(o); }
};
static_assert(Derived{{1}}.equals({1}) && !Derived{{1}}.equals({2}));
} // namespace hidden_order
