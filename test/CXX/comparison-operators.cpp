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
void test() {
  D d;
  E e;
  G g;
  printf("%d %d %d\n", d <= d, e <=> e, g == g);
}
} // namespace named_members

int main() {
  named_members::test();
}
