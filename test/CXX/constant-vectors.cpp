// Vectors and complex numbers in constant expressions: operators, elements, assignments, members, calls.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
typedef float V4 __attribute__((vector_size(16))); typedef int I4 __attribute__((vector_size(16))); typedef long long L2 __attribute__((vector_size(16)));
typedef float F3 __attribute__((ext_vector_type(3))); typedef unsigned char B16 __attribute__((vector_size(16)));
constexpr V4 v = {1, 2, 3, 0}; constexpr V4 r = v[0] + v; constexpr V4 build(float x, float y) { return (V4){x, y, x + y}; } constexpr V4 b = build(1, 2) * 2 - v;
constexpr I4 sum(I4 a, int n) { I4 s = {}; for (int i = 0; i < n; ++i) { s += a; s[i & 3] ^= i; a <<= 1; } return -s | ~a; }
constexpr I4 s = sum((I4){1, 2, 3, 4}, 6), c = v > 1.5f, z = {}; constexpr F3 f = 2, g = f * 3 + F3{1, 2, 3}; constexpr F3 x = f.x + g;
struct Rot { V4 axis[2]; int n; constexpr Rot(V4 a, V4 b) : axis{a, b}, n(a[1] + b[2]) {} constexpr float at(int i, int j) const { return axis[i][j]; } }; constexpr Rot rot(v, r);
static_assert(v[0] == 1 && r[2] == 4 && b[1] == 2 && c[0] == 0 && c[1] == -1 && rot.n == 6 && rot.at(1, 1) == 3 && s[0] == sum((I4){1, 2, 3, 4}, 6)[0] && z[3] == 0);
constexpr V4 converted = __builtin_convertvector((I4){1, 2, -3, 4}, V4); constexpr I4 mixed = __builtin_shufflevector((I4){1, 2, 3, 4}, (I4){5, 6, 7, 8}, 0, 7, 1, 5); static_assert(converted[2] == -3 && mixed[1] == 8);
// Both parts of a complex number have a sign.
constexpr long quotient(int a, int b) { _Complex int u = {a, b}; u = u / 2; _Complex long w = u; return __real__ w * 1000 + __imag__ w; } static_assert(quotient(9, -5) == 3998 && quotient(-9, 5) == -3998);
template <class T> void show(T v, int n) { for (int i = 0; i < n; ++i) printf("%g ", (double)v[i]); printf("\n"); }
int main() {
  show(v, 4), show(r, 4), show(b, 4), show(s, 4), show(c, 4), show(z, 4), show(g, 3), show(x, 3), show(rot.axis[1], 4), show(converted, 4), show(mixed, 4);
  constexpr V4 local = v + v; static constexpr I4 table[2] = {{1, 2, 3, 4}, sum((I4){1, 1, 1, 1}, 2)}; auto l = [] { return table[1][0]; }; const V4 k = local; show(local, 4), show(table[1], 4), show(k, 4);
  printf("%d %d\n", l(), (int)sizeof(l));
}
// The operands of && and || are compared with 0 by themselves. clang takes the bits of the second one, so -0.0 is true.
typedef float F4 __attribute__((vector_size(16)));
typedef signed char SC16 __attribute__((vector_size(16)));
#ifdef __lamvil__
constexpr I4 both = (I4){1, 1, 0, 1} && (F4){-0.0f, 2, 3, 0}, either = (F4){-0.0f, 2, 0, 0} || (I4){0, 0, 1, 0};
static_assert(both[0] == 0 && both[1] == -1 && both[2] == 0 && both[3] == 0);
static_assert(either[0] == 0 && either[1] == -1 && either[2] == -1 && either[3] == 0);
#endif
int positive(SC16 a, SC16 b) { return (a && (b > 0))[1]; }
