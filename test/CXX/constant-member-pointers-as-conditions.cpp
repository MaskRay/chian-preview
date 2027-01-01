// A null pointer to a data member is -1, and a pointer to the first member is 0.
// RUN: %S/Inputs/compare.sh %s %t output
#include <cstdio>
struct S {
  int first, second;
  int f() { return 1; }
};
constexpr int S::*null = nullptr, S::*first = &S::first, S::*second = &S::second;
constexpr int (S::*null_function)() = nullptr, (S::*function)() = &S::f;
struct Holder {
  int S::*p;
};
template <int S::*P> int inTemplate() { return P ? 1 : 2; }
template <class T> const char *kind(T p) { return p ? "set" : "null"; }
bool returned() { return null; }
int main() {
  constexpr Holder holder{};
  printf("%d %d %d %d %d\n", !null, !first, !second, !null_function, !function);
  printf("%d %d %d\n", bool(null), bool(first), !holder.p);
  printf("%d %d %d\n", null && true, null || false, first || false);
  printf("%d %d\n", inTemplate<nullptr>(), inTemplate<&S::first>());
  printf("%s %s %d\n", kind(null), kind(first), returned());
  if (null)
    puts("wrong");
  while (null) {
    puts("wrong");
    break;
  }
  if (int S::*p = first)
    printf("%d\n", S{5, 6}.*p);
}
