// Bit-fields wider than their types, and fields that share bytes.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
#define NUA [[no_unique_address]]
struct E {}; struct F : E {}; struct T { T() {} int a; char b; }; struct G { E e; }; struct V { virtual ~V() {} char c; };
struct A1 { NUA E e; int i; }; struct A2 { NUA E e; NUA E f; int i; }; struct A3 { NUA T t; char c; }; struct A4 { int i; NUA E e; char c; NUA F f; };
struct A5 { NUA E a; }; struct A6 : A5 { int i; }; struct A7 { NUA V v; char d; NUA A3 x; short s; }; struct A8 { int b : 3; NUA E e; int c : 4; int d : 20; };
struct A9 : E { NUA E e; char c; }; struct A10 { NUA A5 a; NUA E e; NUA G g; char c; }; union U1 { NUA E e; char c; NUA T t; };
struct W1 { int a : 45; char b; }; struct W2 { char a : 13; char b : 2; int c; }; struct W3 { long l : 100; int : 40; char d : 3; }; struct W4 { bool b : 8; bool c : 7; }; struct W5 { int a : 4; char : 45; int c : 5; }; union W6 { int a : 70; char c; }; struct __attribute__((packed)) W7 { char x; int a : 40; char y; };
struct Tail { T t; char c; }; struct Tail2 : T { char c; };
struct P1 { P1() = default; int a; char b; }; struct P1d : P1 { char c; }; struct P1m { NUA P1 p; char c; };
struct P2 : E, F { P2() = default; int a; char b; }; struct P2d : P2 { char c; };
struct P3 : E { int a; NUA E e; char b; }; struct P3d : P3 { char c; };
struct P4 : E { E e; int a; char b; }; struct P4d : P4 { char c; };
// The attribute does not apply to bases.
struct __attribute__((packed)) Q1 : P1 { char c; }; struct __attribute__((packed)) Q2 : virtual T { char c; };
#define S(x) printf(#x " %zu %zu\n", sizeof(x), alignof(x))
#define O(x, f) { alignas(16) char m[sizeof(x)]; x *p = (x *)m; printf(#x "." #f " %d\n", int((char *)&p->f - m)); }
void dump(const void *p, unsigned n) { for (unsigned i = 0; i < n; ++i) printf("%02x", ((const unsigned char *)p)[i]); printf("\n"); }
int main() {
  S(A1); S(A2); S(A3); S(A4); S(A5); S(A6); S(A7); S(A8); S(A9); S(A10); S(U1); S(W1); S(W2); S(W3); S(W4); S(W5); S(W6); S(W7); S(Tail); S(Tail2);
  S(P1d); S(P1m); S(P2d); S(P3d); S(P4d); S(Q1); S(Q2);
  O(A1, i) O(A2, f) O(A2, i) O(A3, c) O(A4, c) O(A4, f) O(A6, i) O(A7, d) O(A7, x) O(A7, s) O(A9, e) O(A9, c) O(A10, e) O(A10, g) O(A10, c) O(W1, b) O(W2, c) O(W7, y)
  O(P1d, c) O(P1m, c) O(P2d, c) O(P3d, c) O(P4d, c)
  A8 a = {}; a.b = -1; dump(&a, sizeof a); a.c = -1; dump(&a, sizeof a); a.d = 1; dump(&a, sizeof a);
  W1 w1 = {}; w1.a = -2; w1.b = 3; dump(&w1, sizeof w1); W2 w2 = {}; w2.a = -2; w2.b = 1; dump(&w2, sizeof w2); W3 w3 = {}; w3.l = -5; w3.d = 3; dump(&w3, sizeof w3); printf("%ld %d\n", (long)w3.l, w3.d);
  W4 w4 = {}; w4.b = true; w4.c = true; dump(&w4, sizeof w4); W5 w5 = {}; w5.a = 3; w5.c = 9; dump(&w5, sizeof w5); W7 w7 = {}; w7.x = 1; w7.a = -1; w7.y = 2; dump(&w7, sizeof w7);
  A3 t3; t3.t.a = 1, t3.t.b = 2, t3.c = 9; T u; u.a = 5, u.b = 6; t3.t = u; printf("%d %d %d\n", t3.t.a, t3.t.b, t3.c); A1 x{{}, 7}; A1 y = x; x.e = E(); y.e = x.e; printf("%d %d\n", x.i, y.i);
}
