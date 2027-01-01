; Each vector of a constant structure is a constant of its own.
; RUN: lamvil-bridge -O2 -emit=obj %s -o %t.o && llvm-objdump -dr --no-show-raw-insn --no-leading-addr %t.o | FileCheck %s
; RUN: llvm-objdump -s -j .rodata.cst16 %t.o | FileCheck %s --check-prefix=DATA
; DATA:      01000000 02000000 03000000 04000000
; DATA-NEXT: 05000000 06000000 07000000 08000000
target datalayout = "e-m:e-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-f80:128-n8:16:32:64-S128"
target triple = "x86_64-unknown-linux-gnu"
%S = type { <4 x i32>, <4 x i32> }
; CHECK-LABEL: <data>:
; CHECK:         movups {{.*}}, %xmm0
; CHECK-NEXT:    R_X86_64_PC32 .LCPI0_0-0x4
; CHECK:         movups {{.*}}, %xmm1
; CHECK-NEXT:    R_X86_64_PC32 .LCPI0_1-0x4
define %S @data() {
  ret %S { <4 x i32> <i32 1, i32 2, i32 3, i32 4>, <4 x i32> <i32 5, i32 6, i32 7, i32 8> }
}
; CHECK-LABEL: <null>:
; CHECK:         xorps %xmm0, %xmm0
; CHECK-NEXT:    xorps %xmm1, %xmm1
define %S @null() {
  ret %S zeroinitializer
}
