// dynamic_cast in constant expressions, with private bases and to other parts, gives what it gives at run time.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t output
extern "C" int printf(const char *, ...);
struct A { virtual void a() {} }; struct B : A {}; class C : B {}; struct D : C {}; struct CC : B {}; class DD : CC {}; struct E : D, CC {}; struct G { virtual ~G() = default; }; struct H : A, G {}; struct I : B, CC {}; struct J : H { int j; };
constexpr D d; constexpr DD dd; constexpr E e; constexpr H h; constexpr J j{}; 
#define ALL(X) X(D, (A *)&d) X(D, (B *)&d) X(D, (C *)&d) X(C, (B *)&d) X(DD, (A *)&dd) X(E, (A *)(D *)&e) X(E, (C *)(D *)&e) X(E, (B *)(CC *)&e) X(CC, (B *)(CC *)&e) X(CC, (C *)(D *)&e) X(G, (const A *)&h) X(A, (const G *)&h) X(J, (const G *)&j) X(B, (const G *)&j) X(H, (const A *)&j) X(B, (const A *)&d)
// The dynamic type of a mutable member is known, though its value is not.
struct Number : A, G { int value = 1; constexpr virtual int get() const { return 7; } };
struct Holder { mutable Number number; mutable Number array[2]; };
constexpr Holder holder;
constexpr const A *first = &holder.number;
constexpr const G *second = &holder.array[1];
static_assert(dynamic_cast<const G *>(first) == &holder.number && dynamic_cast<const Number *>(second) == &holder.array[1]);
static_assert(dynamic_cast<const void *>(second) == &holder.array[1] && holder.number.get() == 7);
int main() {
#define SHOW(T, P) { constexpr bool k = dynamic_cast<const T *>(P) != nullptr; auto *volatile p = P; printf("%d%d ", k, dynamic_cast<const T *>(p) != nullptr); }
  ALL(SHOW)
  printf("\n");
}
