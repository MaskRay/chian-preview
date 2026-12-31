; RUN: llvm-as %s -o %t.bc && lamvil-bridge -verify -passes=split-copies -emit=ll %t.bc -o - | FileCheck %s
target datalayout = "e-m:e-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-f80:128-n8:16:32:64-S128"
declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)
declare void @llvm.lifetime.start.p0(ptr)
declare void @slow(ptr)

; The parts were stored before the branch. The object is still in memory for the call. Bytes that nothing was stored to
; since the object began are padding.
; CHECK-LABEL: @parts
; CHECK:         call void @slow(
; CHECK-NOT:     memcpy
; CHECK:         store i64 %1, ptr %0, align 8
; CHECK-NEXT:    [[P:%.*]] = getelementptr inbounds i8, ptr %0, i64 8
; CHECK-NEXT:    store i32 %2, ptr [[P]], align 8
; CHECK-NEXT:    ret void
define void @parts(ptr %0, i64 %1, i32 %2, i1 %c) {
  %a = alloca [16 x i8], align 8
  call void @llvm.lifetime.start.p0(ptr %a)
  %a8 = getelementptr i8, ptr %a, i64 8
  store i32 7, ptr %a8
  store i64 %1, ptr %a
  store i32 %2, ptr %a8
  br i1 %c, label %x, label %y
x:
  call void @slow(ptr %a)
  ret void
y:
  call void @llvm.memcpy.p0.p0.i64(ptr align 8 %0, ptr align 8 %a, i64 16, i1 false)
  ret void
}

; A small object is one number.
; CHECK-LABEL: @number
; CHECK:         store i64
; CHECK-NEXT:    store i32 %1, ptr %0, align 4
; CHECK-NEXT:    [[P:%.*]] = getelementptr inbounds i8, ptr %0, i64 4
; CHECK-NEXT:    store float %2, ptr [[P]], align 4
define void @number(ptr %0, i32 %1, float %2, ptr %q) {
  %a = alloca i64
  %a4 = getelementptr i8, ptr %a, i64 4
  store i32 %1, ptr %a
  store float %2, ptr %a4
  %v = load i64, ptr %a
  store i64 1, ptr %q
  store i64 %v, ptr %0, align 4
  call void @slow(ptr %a)
  ret void
}

; Something else may have written to the object, one byte is not known, a store covers a half of another, or the copy
; is volatile.
; CHECK-LABEL: @others
; CHECK-COUNT-4: call void @llvm.memcpy
define void @others(ptr %0, i64 %1, i32 %2) {
  %a = alloca [16 x i8], align 8
  %a4 = getelementptr i8, ptr %a, i64 4
  %a8 = getelementptr i8, ptr %a, i64 8
  store i64 %1, ptr %a
  call void @slow(ptr %a)
  call void @llvm.memcpy.p0.p0.i64(ptr %0, ptr %a, i64 8, i1 false)
  store i64 %1, ptr %a
  store i32 %2, ptr %a8
  call void @llvm.memcpy.p0.p0.i64(ptr %0, ptr %a, i64 13, i1 false)
  store i64 %1, ptr %a
  store i32 %2, ptr %a4
  call void @llvm.memcpy.p0.p0.i64(ptr %0, ptr %a, i64 8, i1 false)
  store i64 %1, ptr %a
  call void @llvm.memcpy.p0.p0.i64(ptr %0, ptr %a, i64 8, i1 true)
  ret void
}
