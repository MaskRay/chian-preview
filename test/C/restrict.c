// What a restrict parameter points to does not overlap what other parameters point to.
// RUN: lamvil -w -fno-clang -std=c17 -O2 -emit-llvm -c %s -o - | FileCheck --check-prefixes=CHECK,C %s
// RUN: lamvil -x c++ -w -fno-clang -O2 -emit-llvm -c %s -o - | FileCheck %s
#ifdef __cplusplus
#define restrict __restrict
extern "C"
#endif
// CHECK-LABEL: @pointers(
// CHECK: ret i32 1
int pointers(int *restrict a, int *restrict b) { *a = 1, *b = 2; return *a; }
#ifdef __cplusplus
extern "C"
#endif
// CHECK-LABEL: @other(
// CHECK: ret i32 1
int other(int *restrict a, int *b) { *a = 1, *b = 2; return *a; }
#ifdef __cplusplus
extern "C"
#endif
// CHECK-LABEL: @pointees(
// CHECK: ret i32 %
int pointees(int *restrict *a, int *restrict *b) { **a = 1, **b = 2; return **a; }
#ifndef __cplusplus
// C-LABEL: @brackets(
// C: ret i32 1
int brackets(int a[restrict], int b[restrict static 1]) { *a = 1, *b = 2; return *a; }
// C-LABEL: @old(
// C: ret i32 1
int old(a, b) int *restrict a, b[restrict]; { *a = 1, *b = 2; return *a; }
#endif
