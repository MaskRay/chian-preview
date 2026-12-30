// ext_vector_type and vectors of GCC: conversions, elements by name, operators.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
template <class T, int N> using V = T __attribute__((ext_vector_type(N)));
typedef int int2 __attribute__((ext_vector_type(2)));
typedef float float4 __attribute__((ext_vector_type(4)));
typedef int int4 __attribute__((ext_vector_type(4)));
typedef unsigned char uchar16 __attribute__((ext_vector_type(16)));
typedef int v4si __attribute__((vector_size(16)));
typedef float v4sf __attribute__((vector_size(16)));
template <class T> void show(const char *name, T v) {
  printf("%s", name);
  for (unsigned i = 0; i != sizeof(v) / sizeof(v[0]); ++i) printf(" %g", double(v[i]));
  printf("\n");
}
template <class T, int N> void show(const char *name, V<T, N> v) {
  printf("%s", name);
  for (int i = 0; i != N; ++i) printf(" %g", double(v[i]));
  printf("\n");
}
int calls = 0;
template <class T> T once(T v) { ++calls; return v; }
void f(float4) { printf("float4\n"); } void f(int2) { printf("int2\n"); }
int over(float4) { return 1; } int over(...) { return 2; }
template <class T> struct Kind { static const int value = 0; };
template <class T, int N> struct Kind<T __attribute__((ext_vector_type(N)))> { static const int value = N; };
template <class T, int N> int sum(V<T, N> v) { int s = 0; for (int i = 0; i != N; ++i) s += v[i]; return s; }
int4 global = 7; const float4 table[2] = {{1, 2, 3, 4}, 5};
int main() {
  long long big = 5;
  show("cast", (int2)big), show("cast", (float4)1.5f), show("cast", static_cast<int4>(2.9)), show("true", (int4)true), show("true", (float4)(big == 5));
  show("double", (float4)big * 2), show("negative", -(int4)3), show("bits", (int4)(float4)1);
  int4 c = {1, -1, 0, 2}, y = {1, 2, 3, 4}, z = {5, 6, 7, 8};
  show("ext ?:", c ? y : z), show("compare ?:", y < 3 ? y : z), show("scalar ?:", y > 2 ? 1 : 0), show("mixed ?:", y > 2 ? y : 9);
  v4si gc = {1, -1, 0, 2}, gy = {1, 2, 3, 4}, gz = {5, 6, 7, 8}; v4sf gf = {1, 0, -0.0f, 3};
  show("gcc ?:", gc ? gy : gz), show("gcc ?:", gf > 0 ? gf : gf + 1), show("gcc !", !gc), show("gcc &&", gc && gy), show("gcc ||", gc || 0), show("gcc !", !gf);
  show("!", !c), show("&&", c && y), show("||", c || 0), show("float ?:", c == 0 ? (float4)1.5f : (float4)2.5f);
  float4 g = 3; g.x = 1; g.w += 4; show("x w", g), show("yx", g.yx), show("s3210", g.s3210), show("lo", g.lo), show("hi", g.hi), show("odd", g.odd), show("even", g.even), show("rgba", g.abgr);
  show("xxxx", once(g).xxxx), printf("%d %g\n", calls, once(g).y); float4 *p = &g; p->z = 9; show("p->z", *p), show("wz", p->wz);
  uchar16 b = 200; b.sf = 1; b.sA = 2; show("sf", b), show("sFa0", b.sFa0), show("uchar >", b > 100), show("uchar ?:", b ? b : (uchar16)1);
  f(g), f((int2)1); printf("%d %d %d\n", over(1), over(g), over("")); printf("%d %d %d\n", Kind<float4>::value, Kind<v4sf>::value, Kind<V<short, 8>>::value);
  printf("%d %d\n", sum<int, 4>(y), sum<short, 8>(3)); show("global", global), show("table", table[calls < 99]); g = 2, show("=", g); global = y, show("=", global);
  int4 w = 1; w.yx = (int2)5; show("yx =", w); w.zw += w.xy; show("zw +=", w); w.hi = 3, w.even = 4; show("even =", w); int4 *q = &w; q->wx *= q->xw; show("wx *=", w); w.xyz.yz = 0; w.xyz.x = 1; show("xyz.yz", w); (once(w).xy); show("value", (int2)(w.xy = 6));
  V<float, 3> f3 = {1, 2, 3}; f3.zy = f3.xx; show("3", f3), show("3 hi", f3.xy * 2), printf("%d %d\n", (int)sizeof(f3), (int)alignof(V<char, 5>)); V<int, 5> f5 = 2; f5.s4 = 9; printf("%d %d\n", f5[0], f5[4]); show("sum3", (V<short, 3>)4 + (short)1);
  show("mixed", c + g), show("mixed", g + c), show("mixed", gc + g), show("mixed", c + gc), show("mixed", c < g); c += g; show("mixed", c);
  calls = 0; show("ext ?:", once(c) ?: z), show("gcc ?:", (++calls, gc) ?: gz), show("?: 5", gc ?: 5); V<unsigned, 2> u = {~0u, 5}; show("unsigned", u ?: 7u); printf("%d\n", calls);
  show("shuffle", __builtin_shufflevector(y, z, 0, 4, 1, 5)); int4 k = y; k += 1; k *= z; k <<= 1; show("compound", k);
}
