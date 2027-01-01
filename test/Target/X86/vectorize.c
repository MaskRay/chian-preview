// Loops that run in vectors at -O2, against clang -O0: each operation on each type, all counts of iterations.
// RUN: clang -w -fwrapv -ffp-contract=off %s -o %t.ref -lm && %t.ref > %t.expected
// RUN: lamvil -w -fno-clang -verify -O2 -fwrapv %s -o %t.O2 -lm && %t.O2 | diff %t.expected -
// RUN: lamvil -w -fno-clang -verify -O2 -fwrapv -c -emit-llvm %s -o - | FileCheck %s
typedef unsigned long size_t;
int printf(const char *, ...);
void *memset(void *, int, size_t);
typedef signed char i8; typedef unsigned char u8; typedef short i16; typedef unsigned short u16; typedef int i32;
typedef unsigned u32; typedef long i64; typedef unsigned long u64; typedef float f32; typedef double f64;
static u64 hash;
__attribute__((noinline)) static void mix(const void *p, size_t n) {
  for (const u8 *c = p; n--; c++) hash = (hash ^ *c) * 0x100000001b3 + (hash >> 31);
}
static char in[3][1024], out[1024];
// `E`, with x and y from the arrays, for each element.
#define MAP(NAME, T, S, E) \
  __attribute__((noinline)) static void NAME(T *restrict q, const S *restrict a, const S *restrict b, int k, long n) { \
    for (long i = 0; i < n; i++) { S x = a[i], y = b[i]; q[i] = E; } }
// All counts up to two vectors of bytes and some.
#define ARRAY(S) (S *)in[(S).5 ? sizeof(S) / 4 : 0]
#define RUN(NAME, T, S, E) \
  hash = 0; for (int n = 0; n < 70; n++) { memset(out, 0, sizeof out); \
    NAME((T *)out + n % 3, ARRAY(S) + n % 5, ARRAY(S) + 40, n, n); mix(out, sizeof out); } \
  printf(#NAME " %lx\n", hash);
#define INT_MAPS(T, M) M(add_##T, T, T, x + y * 3) M(mul_##T, T, T, x * y) M(shift_##T, T, T, (x << 3) ^ (y >> 2)) \
  M(by_##T, T, T, x >> (k & 7)) M(each_##T, T, T, (u64)x >> (y & 7)) M(min_##T, T, T, x < y ? x : y) M(max_##T, T, T, x > y ? x : y) \
  M(eq_##T, T, T, x == y ? 7 : x) M(ne_##T, T, T, x != 5) M(ge_##T, T, T, x >= y ? y : k) M(le_##T, T, T, (x <= y) == (x > 3)) \
  M(xor_##T, T, T, ((x < y) ^ (y < 9)) ? x : 1) M(less_##T, T, T, (x < y) < (y < 4)) M(not_##T, T, T, -(~x & y)) \
  M(cond_##T, T, T, (k > 5 ? x < y : y < 3) ? x : y) M(bool_##T, T, T, (_Bool)(x & 1) ? y : -1)
#define SELECTS(T, M) \
  M(min_##T, T, T, x < y ? x : y) M(min2_##T, T, T, x < y ? y : x) M(max_##T, T, T, x > y ? x : y) M(least_##T, T, T, x <= y ? x : y) \
  M(not_less_##T, T, T, !(x < y) ? x : y) M(not_more_##T, T, T, !(x >= y) ? y : x) M(ueq_##T, T, T, x < y || x > y ? x : 1) \
  M(uno_##T, T, T, x != x ? 2 : y) M(cmp_##T, i32, T, x < y)
#define FP_MAPS(T, M) M(add_##T, T, T, x + y * 3) M(div_##T, T, T, x / y - k) M(neg_##T, T, T, -x) SELECTS(T, M)
#define CASTS(T, S, M) M(T##_of_##S, T, S, (T)x)
#define FROM(S, M) CASTS(i8, S, M) CASTS(u16, S, M) CASTS(i32, S, M) CASTS(i64, S, M) CASTS(f32, S, M) CASTS(f64, S, M)
#define ALL(M) INT_MAPS(i8, M) INT_MAPS(u8, M) INT_MAPS(i16, M) INT_MAPS(u16, M) INT_MAPS(i32, M) INT_MAPS(u32, M) INT_MAPS(i64, M) INT_MAPS(u64, M) \
  FP_MAPS(f32, M) FP_MAPS(f64, M) FROM(i8, M) FROM(u8, M) FROM(i16, M) FROM(u16, M) FROM(i32, M) FROM(u32, M) FROM(i64, M) FROM(u64, M) \
  CASTS(f64, f32, M) CASTS(f32, f64, M) CASTS(i8, f32, M) CASTS(i32, f32, M) CASTS(i64, f32, M) CASTS(i16, f64, M) CASTS(i32, f64, M) CASTS(u32, f64, M)
ALL(MAP)
// Reductions, with a value from before the loop.
#define FOLD(NAME, T, E) \
  __attribute__((noinline)) static T NAME(const T *a, T s, long n) { for (long i = 0; i < n; i++) { T x = a[i]; E; } return s; }
#define FOLDS(T, M) M(sum_##T, T, s += x) M(difference_##T, T, s -= x) M(product_##T, T, s *= x) M(any_##T, T, s |= x) M(all_##T, T, s &= x) \
  M(parity_##T, T, s ^= x) M(least_of_##T, T, s = x < s ? x : s) M(greatest_of_##T, T, s = x > s ? x : s) M(count_##T, T, if (x > 9) s++)
#define ALL_FOLDS(M) FOLDS(i8, M) FOLDS(u16, M) FOLDS(i32, M) FOLDS(u32, M) FOLDS(i64, M)
ALL_FOLDS(FOLD)
#define RUN_FOLD(NAME, T, E) hash = 0; for (int n = 0; n < 70; n++) { T s = NAME((T *)in[0] + n % 5, n - 9, n); mix(&s, sizeof s); } printf(#NAME " %lx\n", hash);
// Accesses in reverse, with a stride, of one element, and with counters.
#define SHAPE(NAME, ...) __attribute__((noinline)) static void NAME(i32 *restrict q, const i32 *restrict a, const u8 *restrict b, int k, long n) { __VA_ARGS__ }
SHAPE(reverse, for (long i = n; --i >= 0;) q[i] = a[n - 1 - i] + a[i];)
SHAPE(reverse_bytes, for (long i = 0; i < n; i++) q[i] = b[n - 1 - i];)
SHAPE(stride, for (long i = 0; i < n; i++) q[2 * i] = a[3 * i] * a[2 * i + 1];)
SHAPE(constant, for (int i = 0; i < 16; i++) q[i] = a[2] + i * 5;)
SHAPE(counted, for (long i = 0; i < n; i++) q[i] = a[i] ^ (i32)(i + 1);)
SHAPE(counted_down, for (long i = n; i-- > 0;) q[i] = a[i] ^ (i32)i;)
SHAPE(rotate, for (long i = 0; i < n; i++) { unsigned short *p = (unsigned short *)q + 2 * i; *p = *p << 8 | *p >> 8; })
SHAPE(steps, for (i32 *e = q + n; q < e; q++, a++, b += 2) *q = *a ^ b[1];)
SHAPE(distance, for (long i = 0; i < n; i++) q[i + 4] = q[i] + a[i];)
SHAPE(too_near, for (long i = 0; i < n; i++) q[i + 1] = q[i] + a[i];)
__attribute__((noinline)) static void overlap(i32 *q, const i32 *a, long n) { for (long i = 0; i < n; i++) q[i] = a[i] + 1; }
// Both are written, before and after the other is read.
__attribute__((noinline)) static void overlap_both(i32 *q, i32 *a, long n) { for (long i = 0; i < n; i++) q[i] = a[i + 1] + 1, a[i + 3] ^= q[i + 2]; }
__attribute__((noinline)) static void overlap_down(i32 *q, i32 *a, long n) { for (long i = n; i-- > 0;) q[i] = a[i + 1] + 1, a[i + 3] ^= q[i + 2]; }
// Extremes ignore NaN if the start is none. Of zeros with different signs, the first one stays.
#define EXTREME(NAME, T, START, X, OP) \
  __attribute__((noinline)) static T NAME(const T *a, long n) { T m = START; for (long i = 0; i < n; i++) if (X OP m) m = X; return m; }
EXTREME(greatest, f32, a[0], a[i], >) EXTREME(least, f64, 1e30, a[i], <)
EXTREME(max_positive, f64, 0, a[i], >) EXTREME(max_abs, f32, -1, __builtin_fabsf(a[i]), >)
// Sums whose order has to stay, with enough to do before.
#define P(E) ((((E) * y + x) * x - y) * y + 1)
#define ORDER(T) __attribute__((noinline)) static T order_##T(const T *a, int k, long n) { \
  T s = k; for (long i = 0; i < n; i++) { T x = a[i] / 64, y = a[i + 40] / 64; s += P(P(x)) * P(y); s = P(P(y)) - s; } return s; }
ORDER(f32) ORDER(f64)
#define RUN_ORDER(T) hash = 0; for (int n = 0; n < 40; n++) { T s = order_##T(ARRAY(T) + n % 5, n, n); mix(&s, sizeof s); } printf("order_" #T " %lx\n", hash);
// Loops without another effect than the values after them.
__attribute__((noinline)) static void only_counts(i32 *out, i32 *in, u8 *k, i64 n, i32 from) {
  u8 r = 3; i64 i = from - 20, last; char *p = (char *)out;
  do last = i, r += 200, p += 12; while (++i < n);
  out[0] = i, out[1] = last, out[2] = r, out[3] = p - (char *)out;
}
// Endless for the greatest n.
__attribute__((noinline)) static void may_not_end(i32 *out, i32 *in, u8 *k, i64 n, u32 end) {
  u32 r = 0, i = 0;
  while (i <= end) i++, r += 3;
  *out = r;
}
// Pairs of neighbours.
__attribute__((noinline)) static void products(f32 *restrict q, const f32 *a, const f32 *b, i64 n) {
  for (i64 i = 0; i < n; i++) q[2 * i + 1] = a[2 * i] * b[2 * i + 1] + a[2 * i + 1] * b[2 * i], q[2 * i] = a[2 * i] * b[2 * i] - a[2 * i + 1] * b[2 * i + 1];
}
__attribute__((noinline)) static void pairs(i32 *restrict out, i32 *restrict in, u8 *k, i64 n, i32 from) {
  for (i64 i = 0; i < n; i++) { i32 x = in[2 * i]; in[2 * i] = in[2 * i + 1] + from, in[2 * i + 1] = x; }
  // The second load cannot move above the store.
  for (i64 i = 0; i < n; i++) { i32 x = in[2 * i]; in[2 * i + 9] = i * from; out[i] = x - in[2 * i + 1]; }
  for (i64 i = from; i < 2 * n; i++) out[i] ^= in[2 * i - 1] - in[2 * i] * 3;
  products((f32 *)out + 100, (f32 *)k + 44, (f32 *)k + 130, n);
}
// Loads of what the iteration before stored, also two iterations before, or loaded.
__attribute__((noinline)) static void recurrence(f32 *p, const f32 *restrict a, i64 from, i64 n) {
  for (i64 i = from; i < n; i++) p[i + 2] = p[i + 1] * a[i] - p[i] * a[i + 9];
}
__attribute__((noinline)) static void overwrite(i32 *p, i32 *q, i64 n) {
  for (i64 i = 0; i < n; i++) p[i + 1] = p[i] + 3, q[i] = i;
}
__attribute__((noinline)) static void reuse(i32 *restrict out, i32 *restrict in, u8 *k, i64 n, i32 from) {
  recurrence((f32 *)out, (f32 *)k, from / 2, n);
  for (i64 i = n; i > 0; i--) out[60 + i] = in[i - 1] - in[i] * in[i + 1], out[59 + i] ^= out[62 + i];
  // The byte that is stored changes what the next iteration loads.
  for (i64 i = 0; i < n; i++) out[121 + i] = out[120 + i] * 5 + from, ((u8 *)out)[4 * i + 486] ^= i;
  overwrite(out + 180, out + 177 + from % 7, n);
}
// In vectors if the step is 1.
__attribute__((noinline)) static void any_step(i32 *restrict out, i32 *restrict in, i64 n, i64 step) {
  i64 o = 0, i = 0;
  for (i64 j = 0; j < n; j++) out[o] += in[i + 1] * 3, o += step, i += step;
  out[90] = o;
}
static void all_steps(i32 *out, i32 *in, u8 *k, i64 n, i32 from) { any_step(out, in, n, from % 3); }
// Calls of memcpy and memset, up and down.
__attribute__((noinline)) static void only_copies(i32 *restrict out, i32 *restrict in, u8 *restrict k, i64 n, i32 from) {
  f64 zeros[80]; u8 bytes[143]; i64 i;
  for (i = 0; i < 143; i++) bytes[i] = k[i + n];
  for (i = 78; i >= 0; i--) zeros[i] = 0;
  zeros[n] = 5, zeros[79] = bytes[n * 3];
  for (i = 90; i > 0; i--) out[i] = in[i + n];
  mix(zeros, sizeof zeros), mix(bytes, sizeof bytes);
}
// The generator of functions with a long double has no vectors.
__attribute__((noinline)) static void long_double(i32 *restrict out, i32 *restrict in, u8 *k, i64 n, i32 from) {
  long double sum = from;
  for (i64 i = 0; i < n; i++) out[i] = in[i] + from;
  out[90] = sum * n;
}
#define RUN_SHAPE(NAME) hash = 0; for (int n = 0; n < 40; n++) { memset(out, n, sizeof out); NAME((i32 *)out + 1, (i32 *)in[0] + n % 5, (u8 *)in[1], n, n); mix(out, sizeof out); } printf(#NAME " %lx\n", hash);
int main() {
  u32 z = 1;
  for (int i = 0; i < 1024; i++) z = z * 1103515245 + 12345, in[0][i] = z >> 16 & (i & 3 ? 255 : 15);
  for (int i = 0; i < 256; i++) z = z * 1103515245 + 12345, ((f32 *)in[1])[i] = i % 29 == 7 ? -0.0 : (int)(z >> 24) / 4.0f - 30;
  for (int i = 0; i < 128; i++) z = z * 1103515245 + 12345, ((f64 *)in[2])[i] = i % 13 == 7 ? -0.0 : (int)(z >> 24) / 4.0 + 1;
  ALL(RUN) ALL_FOLDS(RUN_FOLD) RUN_ORDER(f32) RUN_ORDER(f64)
  ((f32 *)in[1])[43] = ((f32 *)in[1])[9] = __builtin_nanf(""), ((f64 *)in[2])[44] = ((f64 *)in[2])[11] = __builtin_nan("");
  // The sign of a NaN from an operation differs, so only what selects.
  SELECTS(f32, RUN) SELECTS(f64, RUN)
  RUN_SHAPE(reverse) RUN_SHAPE(reverse_bytes) RUN_SHAPE(stride) RUN_SHAPE(constant) RUN_SHAPE(steps) RUN_SHAPE(counted) RUN_SHAPE(counted_down) RUN_SHAPE(rotate) RUN_SHAPE(distance) RUN_SHAPE(too_near)
  RUN_SHAPE(only_counts) RUN_SHAPE(may_not_end) RUN_SHAPE(pairs) RUN_SHAPE(reuse) RUN_SHAPE(all_steps) RUN_SHAPE(only_copies) RUN_SHAPE(long_double)
  hash = 0;
  static const f64 values[] = {-0.0, 0.0, -1, -2, __builtin_nan(""), 1, 0.0, -0.0};
  for (int k = 0; k < 320; k++) {
    f32 a[40]; f64 b[40];
    for (int i = 0; i < 40; i++) a[i] = b[i] = values[(i * (k / 40 + 1) + k * 5) * 2654435761u >> 16 & (k & 1 ? 3 : 7)];
    f32 r[] = {greatest(a, k % 40), max_abs(a, k % 40)}; f64 q[] = {least(b, k % 40), max_positive(b, k % 40)};
    if (r[0] == r[0]) mix(r, sizeof r);
    mix(q, sizeof q);
  }
  printf("extremes %lx\n", hash);
  hash = 0;
  for (int d = -14; d < 15; d++) {
    i32 *p = (i32 *)out + 20;
    for (int i = 0; i < 100; i++) ((i32 *)out)[i] = i * 77;
    overlap(p, p + d, 50), mix(out, 400), overlap_both(p, p + d, 50), mix(out, 400), overlap_down(p, p + d, 50), mix(out, 400);
  }
  printf("overlap %lx\n", hash);
}
// "null" is only valid for pointers.
// CHECK-LABEL: define {{.*}}@clear(
// CHECK: store [16 x i8] zeroinitializer, ptr
void clear(char *p) {
  for (int i = 0; i != 16; ++i)
    p[i] = 0;
}
// CHECK-LABEL: define {{.*}}@add_i32(
// CHECK: load <4 x i32>
// CHECK-LABEL: define {{.*}}@counted(
// CHECK-NOT: phi <2 x i64>
// CHECK: phi <4 x i32>
// CHECK-LABEL: define {{.*}}@counted_down(
// CHECK-NOT: phi <2 x i64>
// CHECK: phi <4 x i32>
// Gathering is slower than rotating one after the other.
// CHECK-LABEL: define {{.*}}@rotate(
// CHECK-NOT: <8 x i16>
// CHECK-LABEL: define {{.*}}@too_near(
// CHECK-NOT: <4 x i32>
// CHECK-LABEL: define {{.*}}@overlap(
// Only a distance of less than 8 ops is in the way.
// CHECK: icmp ult i64 {{%.*}}, 31
// CHECK: load <4 x i32>
// The sign of a zero needs the scalar loop, unless there are no other zeros than that at the start.
// CHECK-LABEL: define {{.*}}@greatest(
// CHECK: fcmp ogt <4 x float>
// CHECK: [[ZERO:%.*]] = fcmp oeq float
// CHECK-NEXT: freeze i1 [[ZERO]]
// CHECK-LABEL: define {{.*}}@max_positive(
// CHECK: fcmp ogt <2 x double>
// CHECK-NOT: fcmp oeq
// CHECK-LABEL: define {{.*}}@max_abs(
// CHECK: and <4 x i32> {{.*}}, splat (i32 2147483647)
// CHECK: fcmp ogt <4 x float>
// CHECK-NOT: fcmp oeq
// CHECK-LABEL: define {{.*}}@order_f32(
// CHECK: fmul <4 x float>
// CHECK: extractelement <4 x float> {{.*}}, i64 1
// CHECK-NEXT: fadd float
// CHECK-NEXT: extractelement <4 x float> {{.*}}, i64 1
// CHECK-NEXT: fsub float
// CHECK-LABEL: define {{.*}}@only_counts(
// CHECK-NOT: br i1
// CHECK-LABEL: define {{.*}}@may_not_end(
// CHECK: br i1
// CHECK-LABEL: define {{.*}}@only_copies(
// CHECK: call void @llvm.memcpy{{.*}} i64 143,
// CHECK: call void @llvm.memset{{.*}} i64 632,
// CHECK: call void @llvm.memcpy{{.*}} i64 360,
// CHECK-LABEL: define {{.*}}@long_double(
// CHECK: fmul x86_fp80
// CHECK-NOT: x i32>
// CHECK-LABEL: define {{.*}}@products(
// CHECK: load <4 x float>
// CHECK-LABEL: define {{.*}}@recurrence(
// CHECK: %[[TWO:.*]] = phi float [ {{.*}}, %[[P:.*]] ], [ %[[ONE:.*]], %[[B:.*]] ]
// CHECK: %[[ONE]] = phi float [ {{.*}}, %[[P]] ], [ %[[V:.*]], %[[B]] ]
// CHECK-NOT: load float, ptr %v0
// CHECK: store float %[[V]],
// CHECK-LABEL: define {{.*}}@any_step(
// CHECK: load <4 x i32>
// CHECK: %[[STEP:.*]] = freeze i64
// CHECK-NEXT: icmp ne i64 %[[STEP]], 1
