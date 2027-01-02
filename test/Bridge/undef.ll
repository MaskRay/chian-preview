; The IR has no undef: an operand is an arbitrary value, the same for all users, and an element of a constant is 0.
; RUN: llvm-as %s -o %t.bc && lamvil-bridge -verify -bisect-limit=0 -emit=ll %t.bc -o - | FileCheck %s
; RUN: lamvil-bridge -verify -opt-level=2 -emit=ll %t.bc -o - | FileCheck %s --check-prefix=O2
target datalayout = "e-m:e-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-f80:128-n8:16:32:64-S128"
target triple = "x86_64-unknown-linux-gnu"

; CHECK: @padded = global { i32, [4 x i8], <2 x i16> } { i32 5, [4 x i8] zeroinitializer, <2 x i16> <i16 0, i16 7> }
; CHECK: @unset = global [3 x i32] zeroinitializer
@padded = global { i32, [4 x i8], <2 x i16> } { i32 5, [4 x i8] undef, <2 x i16> <i16 undef, i16 7> }
@unset = global [3 x i32] undef

declare void @use(i32, i32, ptr, <4 x i32>)

; CHECK-LABEL: define i32 @f(
; CHECK-DAG:     [[I:%.*]] = freeze i32 poison
; CHECK-DAG:     [[P:%.*]] = freeze ptr poison
; CHECK:         phi i32 [ %x, {{.*}} ], [ [[I]], %0 ]
; CHECK:         call void @use(i32 [[I]], i32 [[I]], ptr [[P]], <4 x i32> <i32 1, i32 0, i32 3, i32 poison>)
; O2-LABEL: define i32 @f(
; O2:         call void @use(i32 0, i32 0, ptr null, <4 x i32> <i32 1, i32 0, i32 3, i32 poison>)
define i32 @f(i1 %c, i32 %x) {
  br i1 %c, label %1, label %2

1:
  br label %2

2:
  %p = phi i32 [ %x, %1 ], [ undef, %0 ]
  call void @use(i32 undef, i32 undef, ptr undef, <4 x i32> <i32 1, i32 undef, i32 3, i32 poison>)
  ret i32 %p
}
