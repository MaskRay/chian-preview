// Options that change the meaning of code, and those that lamvil leaves to clang.
// RUN: lamvil -fno-clang -O1 -emit-llvm %s -o - | FileCheck %s --check-prefixes=CHECK,NSW
// RUN: lamvil -fno-clang -O1 -fwrapv -emit-llvm %s -o - | FileCheck %s --check-prefixes=CHECK,WRAP
// RUN: lamvil -stats -O1 -ffast-math -c %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=FAST
// RUN: not lamvil -fno-clang -ffast-math -c %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=FINAL
// RUN: not lamvil -fno-clang -m32 -c %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=M32
// RUN: not lamvil -fno-clang -DCONVERT -c %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=CONVERT
// RUN: lamvil -fno-clang -DCONVERT -DFUNCTION -Wno-incompatible-pointer-types -Wno-error=int-conversion -c %s -o /dev/null
// RUN: not lamvil -fno-clang -DCONVERT -DFUNCTION -Wno-incompatible-function-pointer-types -c %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=CONVERT
// RUN: not lamvil -fno-clang -DOLD -Wno-implicit-function-declaration -c %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=OLD
// RUN: lamvil -fno-clang -DOLD -Wno-implicit-int -c %s -o /dev/null
// RUN: lamvil -fno-clang -c %s -o %t.o && readelf -rW %t.o | FileCheck %s --check-prefix=PIE
// RUN: lamvil -fno-clang -fno-pie -c %s -o %t.o && readelf -rW %t.o | FileCheck %s --check-prefix=NOPIE
// PIE:   R_X86_64_REX_GOTPCRELX {{.*}} elsewhere
// NOPIE: R_X86_64_PC32 {{.*}} elsewhere
// OLD: error: type specifier missing, defaults to 'int'; ISO C99 and later do not support implicit int
// Only the first error is printed: with -DFUNCTION, the conversion of the function is none.
// CONVERT: error: incompatible pointer types assigning to 'int *' from 'float *'
// FAST: stats	front end: -ffast-math	1
// FINAL: options.c: -ffast-math is not supported yet
// M32: error: -m32 is not supported yet
// CHECK-LABEL: @add(
// NSW:  add nsw i32
// WRAP: add i32
int add(int a, int b) { return a + b; }
extern int elsewhere;
int *addressOf(void) { return &elsewhere; }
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
#ifdef OLD
static number = 3;
implicit(a, b) register b; { register i = a; const c = 1; return i + b + c + number; }
#endif
