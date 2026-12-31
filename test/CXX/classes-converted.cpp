// Which constructors and conversion functions make an object of one class out of one of another.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
#include <initializer_list>
extern "C" int printf(const char *, ...);
int n(int k) { printf(" %d", k); return k; }
#define P(x) (printf("%s:", #x), (void)(x), printf("\n"))
struct Raw {}; template <class T> T &one() { static T t{Raw()}; return t; } template <class T> T make() { return T{Raw()}; } template <class T> void take(T) {}
template <class T> T &&moved(T &t) { return static_cast<T &&>(t); }
namespace conditional {
struct C { explicit C(Raw) {} C(const C &) { n(1); } }; struct Moves { operator const C &&() const { n(2); return moved(one<C>()); } }; struct Refers { operator const C &() const { n(3); return one<C>(); } };
struct ToInt { operator int &&() const { static int i = 5; return moved(i); } };
struct D { explicit D(Raw) {} }; struct E { explicit E(Raw) {} E(const D &) = delete; operator D() const { n(4); return D(Raw()); } };
struct F { explicit F(Raw) {} F(const D &) { n(5); } operator D &() const = delete; };
void run() {
  const C c{Raw()}; Moves m; Refers r; D d{Raw()}; E e{Raw()}; F f{Raw()}; const int i = 3; ToInt t; bool yes = true, no = false;
  P(yes ? c : m); P(no ? c : m); P(yes ? c : r); P(no ? c : r); P(yes ? e : d); P(no ? e : d); P(yes ? f : d); P(no ? f : d);
  const int &same = yes ? i : t; printf("%d\n", &same == &i);
}
} // namespace conditional
int main() {
  conditional::run();
}
