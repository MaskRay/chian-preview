; Only functions that may use vector registers get vectors, and not the loops for
; which the source forbids them.
; RUN: opt -mtriple=x86_64 %s -o %t.bc && lamvil-bridge -passes=loop-vectorize -emit=ll %t.bc -o - | FileCheck %s --check-prefixes=CHECK,VEC
; RUN: opt -mtriple=aarch64 %s -o %t.bc && lamvil-bridge -passes=loop-vectorize -emit=ll %t.bc -o - | FileCheck %s --check-prefixes=CHECK,VEC
; RUN: opt -mtriple=riscv64 %s -o %t.bc && lamvil-bridge -passes=loop-vectorize -emit=ll %t.bc -o - | FileCheck %s --implicit-check-not='4 x i32'

; CHECK-LABEL: @default(
; VEC:           store <4 x i32>
define void @default(ptr %0) {
  br label %loop
loop:
  %i = phi i64 [ 0, %1 ], [ %j, %loop ]
  %p = getelementptr inbounds i32, ptr %0, i64 %i
  store i32 7, ptr %p
  %j = add nuw i64 %i, 1
  %c = icmp eq i64 %j, 1024
  br i1 %c, label %exit, label %loop
exit:
  ret void
}

; CHECK-LABEL: @no_registers(
; CHECK-NOT:     <4 x i32>
define void @no_registers(ptr %0) "target-features"="-neon,-sse2" {
  br label %loop
loop:
  %i = phi i64 [ 0, %1 ], [ %j, %loop ]
  %p = getelementptr inbounds i32, ptr %0, i64 %i
  store i32 7, ptr %p
  %j = add nuw i64 %i, 1
  %c = icmp eq i64 %j, 1024
  br i1 %c, label %exit, label %loop
exit:
  ret void
}

; #pragma clang loop vectorize(disable)
; CHECK-LABEL: @disabled(
; CHECK-NOT:     <4 x i32>
define void @disabled(ptr %0) {
  br label %loop
loop:
  %i = phi i64 [ 0, %1 ], [ %j, %loop ]
  %p = getelementptr inbounds i32, ptr %0, i64 %i
  store i32 7, ptr %p
  %j = add nuw i64 %i, 1
  %c = icmp eq i64 %j, 1024
  br i1 %c, label %exit, label %loop, !llvm.loop !0
exit:
  ret void
}
!0 = distinct !{!0, !1}
!1 = !{!"llvm.loop.vectorize.width", i32 1}
