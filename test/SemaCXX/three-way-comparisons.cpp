// RUN: %S/Inputs/verify.py %s -std=c++20
// Three-way comparisons. expected-no-diagnostics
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
struct B {
  bool operator==(const B &) const;
  bool operator<(const B &) const;
};
template <typename T> struct Cmp : T {
  std::strong_ordering operator<=>(const Cmp &) const = default;
};
void f() { Cmp<B>() <=> Cmp<B>(); }
struct N {
  B b;
  std::strong_ordering operator<=>(const N &) const = default;
};
void g(N x) { x <=> x; }
struct M {
  B b[2];
  int i;
  std::partial_ordering operator<=>(const M &) const = default;
};
auto h(M x) { return x <=> x; }
bool h2(M x) { return x < x; }
struct K {
  B b;
  auto operator<=>(const K &) const = default;
};
struct L {
  bool operator<(const L &) const;
};
struct L2 {
  L b;
  std::strong_ordering operator<=>(const L2 &) const = default;
};
} // namespace a
namespace t {
struct B {
  int v;
  constexpr bool operator==(const B &o) const { return v == o.v; }
  constexpr bool operator<(const B &o) const { return v < o.v; }
};
struct N {
  B a, b[2];
  std::partial_ordering operator<=>(const N &) const = default;
};
struct S {
  B a, b[2];
  std::strong_ordering operator<=>(const S &) const = default;
};
constexpr N n1{{1}, {{2}, {3}}}, n2{{1}, {{2}, {4}}};
static_assert((n1 <=> n2) < 0);
static_assert(!((n2 <=> n1) < 0) && !((n2 <=> n1) == 0));
static_assert(n1 < n2);
constexpr S s1{{1}, {{2}, {3}}}, s2{{1}, {{1}, {4}}};
static_assert((s2 <=> s1) < 0);
static_assert((s1 <=> s1) == 0);
static_assert(!((s1 <=> s2) < 0) && !((s1 <=> s2) == 0));
} // namespace t
