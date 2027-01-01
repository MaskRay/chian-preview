// Options that change the meaning of code, and those that lamvil leaves to clang.
// RUN: lamvil -fno-clang -O1 -emit-llvm %s -o - | FileCheck %s --check-prefixes=CHECK,NSW
// Those that say what holds without them.
// RUN: lamvil -fno-clang -std=iso9899:2024 -msse2 -fstrict-overflow -fno-fast-math -O1 -emit-llvm %s -o - | FileCheck %s --check-prefixes=CHECK,NSW
// RUN: lamvil -fno-clang -std=c23 -Os -c %s -o %t.o && llvm-nm %t.o | FileCheck %s --check-prefix=C23
// RUN: lamvil -fno-clang -O1 -fno-strict-overflow -emit-llvm %s -o - | FileCheck %s --check-prefixes=CHECK,WRAP
// RUN: lamvil -fno-clang -O2 -fno-inline -c %s -o %t.o && llvm-nm %t.o | FileCheck %s --check-prefix=NOINLINE --implicit-check-not=always
// lamvil defines __lamvil__, and clang does not for the files that lamvil leaves to it.
// RUN: echo 'int a[__lamvil__];' > %t.c && lamvil -fno-clang -c %t.c -o %t.o && not lamvil -fclang -c %t.c -o %t.o
// Without clang, wider types are refused.
// RUN: lamvil -E -dM %s | grep '__BITINT_MAXWIDTH__ 8388608' && lamvil -fno-clang -E -dM %s | grep '__BITINT_MAXWIDTH__ 128'
// RUN: lamvil -fno-clang -E -dM -O2 -fno-inline %s | grep '__NO_INLINE__ 1'
// RUN: lamvil -fno-clang -E -dM -O2 -fno-inline -finline %s | not grep __NO_INLINE__
// RUN: lamvil -fno-clang -O2 -fno-math-errno -c %s -o %t.o && llvm-nm %t.o | FileCheck %s --check-prefix=ERRNO --implicit-check-not=sqrt
// RUN: lamvil -fno-clang -O2 --target=arm64-apple-macosx15 -c %s -o %t.o && llvm-nm %t.o | FileCheck %s --check-prefix=ERRNO --implicit-check-not=sqrt
// RUN: lamvil -fno-clang -E -dM -fno-math-errno %s | grep '__NO_MATH_ERRNO__ 1'
// RUN: lamvil -fno-clang -O2 -fno-math-errno -fno-builtin-malloc -fno-builtin-abs -c %s -o %t.o && llvm-nm %t.o | FileCheck %s --check-prefix=ABS --implicit-check-not=sqrt
// RUN: lamvil -fno-clang -O2 -fno-math-errno -ffreestanding -c %s -o %t.o && llvm-nm %t.o | FileCheck %s --check-prefixes=ABS,SQRT
// RUN: lamvil -fno-clang -fdeclspec -ggdb3 -fexcess-precision=standard -c %s -o /dev/null && not lamvil -fno-clang -fdeclspec -DDECLSPEC -c %s -o /dev/null 2>&1 | grep '__declspec is not supported'
// RUN: lamvil -fno-clang -E -dM -ffreestanding %s | grep '__STDC_HOSTED__ 0'
// RUN: lamvil -stats -O1 -ffast-math -c %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=FAST
// RUN: not lamvil -fno-clang -ffast-math -c %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=FINAL
// RUN: not lamvil -fno-clang -Ofast -c %s -o /dev/null 2>&1 | grep 'error: .*-Ofast is not supported yet'
// RUN: not lamvil -fno-clang -fsemantic-interposition -c %s -o /dev/null
// RUN: lamvil -fno-clang -fPIC -ftls-model=initial-exec -emit-llvm %s -o - | FileCheck %s --check-prefix=TLS
// RUN: not lamvil -fno-clang -ftls-model=none -c %s -o /dev/null
// Another file of the program may go to clang.
// RUN: lamvil -fno-clang --target=arm64-apple-macosx15 -E -dM %s | grep '__ARM_FEATURE_CRC32 1'
// RUN: lamvil -fno-clang --target=arm64-apple-macosx15 -march=armv8.1-a -E -dM %s | grep __ARM_FEATURE_ > %t.arm && grep 'ATOMICS 1' %t.arm && not grep SHA2 %t.arm
// RUN: not lamvil -fno-clang -m32 -c %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=M32
// RUN: not lamvil -fno-clang -DCONVERT -c %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=CONVERT
// RUN: lamvil -fno-clang -DCONVERT -DFUNCTION -Wno-incompatible-pointer-types -Wno-error=int-conversion -c %s -o /dev/null
// RUN: not lamvil -fno-clang -DCONVERT -DFUNCTION -Wno-incompatible-function-pointer-types -c %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=CONVERT
// RUN: not lamvil -fno-clang -DOLD -Wno-implicit-function-declaration -c %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=OLD
// RUN: lamvil -fno-clang -DOLD -Wno-implicit-int -c %s -o /dev/null
// RUN: lamvil -fno-clang -c %s -o %t.o && readelf -rW %t.o | FileCheck %s --check-prefix=PIE
// RUN: lamvil -fno-clang -fno-pie -c %s -o %t.o && readelf -rW %t.o | FileCheck %s --check-prefix=NOPIE
// PIE:   R_X86_64_REX_GOTPCRELX {{.*}} elsewhere
// NOPIE: R_X86_64_32 {{.*}} elsewhere
// OLD: error: type specifier missing, defaults to 'int'; ISO C99 and later do not support implicit int
// Only the first error is printed: with -DFUNCTION, the conversion of the function is none.
// CONVERT: error: incompatible pointer types assigning to 'int *' from 'float *'
// FAST: stats	front end: -ffast-math	1
// FINAL: options.c: -ffast-math is not supported yet
// M32: error: -m32 is not supported yet
#if __STDC_VERSION__ >= 202311 && defined __OPTIMIZE_SIZE__
// Internal, unlike a const variable.
// C23-DAG: r constant
// C23-DAG: R variable
constexpr int constant = 1;
const int variable = 2;
const int *constants[] = {&constant, &variable};
#endif
// CHECK-LABEL: @add(
// NSW:  add nsw i32
// WRAP: add i32
int add(int a, int b) { return a + b; }
// The attribute wins over the option.
// TLS: @by_option = {{.*}}thread_local(initialexec)
// TLS: @by_attribute = {{.*}}thread_local global
__thread int by_option;
__thread int by_attribute __attribute__((tls_model("global-dynamic")));
extern int elsewhere;
int *addressOf(void) { return &elsewhere; }
// NOINLINE: t local
static int local(int x) { return x * 3; }
__attribute__((always_inline)) static inline int always(int x) { return x * 5; }
int caller(int x) { return local(x) + always(x); }
// ERRNO: root
double sqrt(double);
double root(double x) { return sqrt(x); }
// ABS: U abs
// SQRT: U sqrt
int abs(int);
int magnitude(int x) { return abs(x); }
// CHECK-LABEL: @step(
// NSW:  add nsw i32
// WRAP: add i32
void step(int *p) { ++*p; }
#ifdef CONVERT
void convert(int *p, float *q, long i) {
#ifdef FUNCTION
  void (*f)(void) = 0;
  int (*g)(int) = f;
#endif
  p = q;
  p = i;
  i = p;
}
#endif
#ifdef DECLSPEC
__declspec(align(8)) int aligned;
#endif
#ifdef OLD
static number = 3;
implicit(a, b) register b; { register i = a; const c = 1; return i + b + c + number; }
#endif
