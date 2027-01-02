// Items behind a designator are for the parts behind the one that it names, and a value without braces replaces only
// what it covers, as in C. test/C/nested-designators.c has more forms; here classes have constructors.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t output
extern "C" int printf(const char *, ...);
struct Class {
  int i;
  Class() : i(77) {}
  Class(int i) : i(i) {}
  ~Class() {}
};
struct Pair { int x, y; };
struct Bits { int x; int : 3; int y; };
union Union { int i; long l; };
struct Pairs { Pair a[3]; int n; };
struct Classes { Class a[2][2]; int n; };
struct Holes { Bits a[2]; int n; };
struct Strings { char a[2][4]; int n; };
struct Unions { struct { Union u; int k; } a[2]; int n; };
struct Derived : Pair { int z; };
struct Deriveds { Derived a[2]; int n; };
struct Two { int a[2][3]; Pair p; };
struct Reversed { int x, a[2][3]; };
union Arrays { int a[2]; long l; };
void show(const Pairs &v) { for (const Pair &p : v.a) printf("%d %d, ", p.x, p.y); printf("%d\n", v.n); }
void show(const Classes &v) { for (auto &r : v.a) for (const Class &c : r) printf("%d ", c.i); printf("%d\n", v.n); }
void show(const Holes &v) { for (const Bits &b : v.a) printf("%d %d, ", b.x, b.y); printf("%d\n", v.n); }
void show(const Strings &v) { printf("%s %s %d\n", v.a[0], v.a[1], v.n); }
void show(const Unions &v) { for (auto &e : v.a) printf("%d %d, ", e.u.i, e.k); printf("%d\n", v.n); }
void show(const Deriveds &v) { for (auto &d : v.a) printf("%d %d %d, ", d.x, d.y, d.z); printf("%d\n", v.n); }
void show(const Two &v) { for (auto &r : v.a) for (int i : r) printf("%d ", i); printf("%d %d\n", v.p.x, v.p.y); }
int main() {
  // The rest of the aggregates around the part.
  show(Pairs{.a[1] = {1, 2}, 7});
  show(Pairs{.a[1].y = 2, 3, 4, 5});
  show(Pairs{.a[0] = 1, 2, {3}, 4, 5, 6});
  show(Classes{.a[0][1] = 1, 2, Class(3), 4});
  show(Holes{.a[0].x = 1, 2, 3, 4, 5});
  show(Strings{.a[0] = "ab", "cd", 7});
  show(Unions{.a[0].u.i = 1, 2, 3, 4, 5});
  show(Deriveds{.a[0].z = 1, {{2, 3}, 4}, 5});
  Pair p{8, 9};
  show(Pairs{.a[0].y = 1, p, 3, 4, 5});
  // What has a value already.
  show(Two{.p.y = 9, .a[1][2] = 36, .a[0][2] = 40, 41, 42});
  show(Two{.a = {{1, 2, 3}, {4, 5, 6}}, .a[0] = 7, 8, .p = 9});
  show(Two{.a[1] = {1, 2, 3}, .a[0] = 4, 5, 6, 7});
  show(Pairs{1, 2, 3, .a[1].y = 4, 5, .a[0] = {6}});
  // What is behind the value of a range is for its last element.
  show(Two{.a[0 ... 1][0 ... 1] = 1, 2, 3});
  show(Pairs{.a[0 ... 1].x = 1, 2, 3});
  // Elements of the range have different values already, or none.
  show(Two{.a[0][1] = 1, 2, 3, .a[0 ... 1][0] = 7});
  show(Pairs{.a[1] = {1, 2}, .a[0 ... 2].x = 3, 4, 5});
  // An argument must not replace a value, but can have one beside it.
  auto take = [](const Two &v) { show(v); };
  take({.a[1][1] = 1, .a[0][1] = 2, 3, 4});
  [](const Reversed &v) { printf("%d %d %d\n", v.x, v.a[0][0], v.a[1][2]); }({.a[1][2] = 1, .x = 2, 3, 4});
  static_assert(![](auto f) { return requires { f({.a[1][1] = 1, .a[0][1] = 2, 3, 4, 5}); }; }(take));
  static_assert(![](auto f) { return requires { f({.a = {{1, 2}}, .a[0][1] = 3}); }; }(take));
  // A range that is split.
  Pair r[4] = {[0 ... 3] = {1, 2}, [1 ... 2].y = 5, [2] = {6}};
  for (Pair &e : r) printf("%d %d, ", e.x, e.y);
  show(Unions{.a[0].u.l = 1, .a[0].u = 6, 7});
  Arrays u{.a = 1, 2, .a = 3};
  printf("%d %d\n", u.a[0], u.a[1]);
}
