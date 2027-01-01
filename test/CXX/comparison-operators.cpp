// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
// Which function a comparison calls.
#include <compare>
extern "C" int printf(const char *, ...);

// What a using-declaration names is a member of the class, but only for the operator that it names.
namespace named_members {
struct A {
  template <class T> bool operator<=(const T &) const { printf("A<= "); return true; }
  template <class T> int operator<=>(const T &) const { printf("A<=> "); return 0; }
};
struct D : A {
  std::strong_ordering operator<=>(const D &) const { printf("D<=> "); return std::strong_ordering::equal; }
};
struct E : A {
  using A::operator<=>;
};
bool operator<=>(const A &, const E &) { printf("other "); return true; }
struct F {
  bool operator==(const F &) const { printf("F== "); return true; }
};
struct G : F {
  using F::operator==;
};
bool operator==(const F &, const F &) { printf("other "); return true; }
struct H {
  int key;
  template <class T> bool operator==(const T &o) const { printf("%d==%d ", key, o.key); return key == o.key; }
};
struct I : H {
  int key;
  using H::operator==;
};
void test() {
  D d;
  E e;
  G g;
  printf("%d %d %d\n", d <= d, e <=> e, g == g);
  // Neither != takes the reversed form.
  const I i{{3}, 0};
  const H h{0};
  printf("%d\n", i != h);
  printf("%d\n", h != i);
}
} // namespace named_members

// A defaulted comparison finds the operators that are declared before it.
namespace declared_later {
struct M { int k; };
struct Early { M m; bool operator==(const Early &) const; };
struct S { int k; auto operator<=>(const S &) const = default; };
template <class T, class U> bool operator!=(const T &, const U &) { printf("!= "); return true; }
bool operator==(M a, M b) { printf("M== "); return a.k == b.k; }
bool Early::operator==(const Early &) const = default;
struct Late { int k; auto operator<=>(const Late &) const = default; };
void test() {
  printf("%d %d\n", S{1} >= S{2}, Early{1} == Early{1});
  printf("%d\n", Late{1} >= Late{2});
}
} // namespace declared_later

// The base that is nearer counts more than the kind of the reference.
namespace nearer_base {
struct A { operator int() const { return 1; } };
struct B : A { friend bool operator==(const B &, const B &) { printf("B== "); return true; } };
struct D : B {};
void f(A &&) { printf("A&& "); }
void f(const B &) { printf("const B& "); }
void test() {
  const D d{};
  printf("%d %d %d\n", d == D(), D() == D(), D() != D());
  f(D());
  printf("\n");
}
} // namespace nearer_base

// Constraints only decide between a function and one with swapped operands if the parameters agree.
namespace swapped {
struct D {};
struct B {
  template <class T> std::strong_ordering operator<=>(const T &) const { printf("member "); return std::strong_ordering::equal; }
};
template <class T> requires(sizeof(T) > 0)
std::strong_ordering operator<=>(const D &, const T &) { printf("constrained "); return std::strong_ordering::equal; }
void test() {
  B b;
  const D d;
  printf("%d ", b >= d);
  printf("%d\n", d >= b);
}
} // namespace swapped

// But the types of the parts find also those that are declared before its first use.
namespace declared_before_use {
struct M { template <class T> bool operator==(const T &) const { printf("template "); return true; } };
struct S { M m; bool operator==(const S &) const = default; };
struct Early { M m; bool operator==(const Early &) const = default; };
static bool early(const Early &e) { return e == e; }
struct Outside { M m; bool operator==(const Outside &) const; };
inline bool Outside::operator==(const Outside &) const = default;
bool operator==(const M &, M) { printf("function "); return true; }
void test() { printf("%d ", S() == S()); printf("%d ", early({})); printf("%d\n", Outside() == Outside()); }
} // namespace declared_before_use

int main() {
  named_members::test();
  declared_later::test();
  declared_before_use::test();
  nearer_base::test();
  swapped::test();
}
