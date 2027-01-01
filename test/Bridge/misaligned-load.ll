; LLVM compiles functions with types like i256, which lamvil does not support. It
; must not fold an unaligned load into an SSE instruction, which would fault.
; RUN: lamvil-bridge -O2 -emit=obj %s -o %t.o && llvm-objdump -d --no-show-raw-insn --no-leading-addr %t.o | FileCheck %s

target datalayout = "e-m:e-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-f80:128-n8:16:32:64-S128"
target triple = "x86_64-unknown-linux-gnu"
@table = internal constant [32 x i8] c"0123456789abcdef0123456789abcdef", align 16

; CHECK-LABEL: <f>:
; CHECK:     movups {{.*}}(%rip), %xmm1
; CHECK:     xorps %xmm1, %xmm0
; CHECK-NOT: xorps
define <2 x i64> @f(<2 x i64> %a, ptr %p, i256 %i) {
  store i256 %i, ptr %p
  %b = load <2 x i64>, ptr getelementptr (i8, ptr @table, i64 9), align 1
  %x = xor <2 x i64> %a, %b
  ret <2 x i64> %x
}
