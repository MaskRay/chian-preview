// The operand of typeid and sizeof that begins like a type is an expression.
// RUN: %S/Inputs/compare.sh %s %t output
#include <cstdio>
#include <typeinfo>
struct A {
  long x = 3;
  double f() const { return 1; }
};
struct P {
  virtual ~P() {}
};
struct Q : P {};
template <class T> int size(char (*)[sizeof(T().x)]) { return sizeof(T().x); }
int main() {
  Q q;
  std::printf("%s %s %s\n", typeid(A().x).name(), typeid(A().f()).name(), typeid(int(3) + 1.0f).name());
  std::printf("%s %s\n", typeid(A()).name(), typeid(static_cast<P &>(q)).name());
  std::printf("%zu %zu %zu %d\n", sizeof(A().x), sizeof(int() + 1L), sizeof(short(1)), size<A>(nullptr));
  return 0;
}
