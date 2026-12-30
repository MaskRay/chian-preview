// Classes without members have a size but are not passed, against clang.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
struct E {};
struct F { E e; int x; E a[3]; };
union U {};
struct Z { int : 0; };
struct B { int : 3; };
int take(E, int x, E, F f, U, double d) { return x + f.x + int(d); }
E make() { E e = {}; return e; }
int main() {
  F f = {{}, 5, {}};
  printf("%d %d %d %d %d\n", int(sizeof(E)), int(sizeof(F)), int(sizeof(U)), int(sizeof(Z)), int(sizeof(B)));
  printf("%d\n", take(make(), 1, E(), f, U(), 2.5));
}
