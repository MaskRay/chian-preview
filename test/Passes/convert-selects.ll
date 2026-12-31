; RUN: llvm-as %s -o %t.bc && lamvil-bridge -verify -passes=convert-selects -emit=ll %t.bc -o - | FileCheck %s
target datalayout = "e-m:e-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-f80:128-n8:16:32:64-S128"

; The next address comes from the select, which waits for the comparison with what was loaded from the last one. The
; select of the flag also has a late condition, but no later round waits for that.
; CHECK-LABEL: @step
; CHECK:         [[C:%.*]] = icmp slt i8
; CHECK-NOT:     br
; CHECK:         select i1 {{.*}}, i64 1, i64
; CHECK:         br i1 [[C]], label %[[REST:.*]], label %[[OTHER:.*]]
; CHECK:       [[REST]]:
; CHECK-NEXT:    phi i64 [ %0, {{.*}} ], [ {{.*}}, %[[OTHER]] ]
; CHECK-NEXT:    phi i64 [ 1, {{.*}} ], [ 2, %[[OTHER]] ]
define i64 @step(i64 %0, ptr %1, i64 %2) {
  br label %loop
loop:
  %k = phi i64 [ 0, %3 ], [ %next, %loop ]
  %i = phi i64 [ 0, %3 ], [ %i1, %loop ]
  %s = phi i64 [ 0, %3 ], [ %s1, %loop ]
  %flag = phi i64 [ 0, %3 ], [ %flag1, %loop ]
  %p = getelementptr i8, ptr %1, i64 %k
  %a = load i8, ptr %p
  %q = getelementptr i8, ptr %1, i64 %i
  %b = load i8, ptr %q
  %c = icmp slt i8 %a, %b
  %r = getelementptr i8, ptr %q, i8 %a
  %e = load i8, ptr %r
  %z = icmp eq i8 %e, 0
  %flag1 = select i1 %z, i64 1, i64 %flag
  %k1 = add i64 %k, 1
  %next = select i1 %c, i64 %0, i64 %k1
  %by = select i1 %c, i64 1, i64 2
  %s1 = add i64 %s, %by
  %i1 = add i64 %i, 1
  %d = icmp eq i64 %i1, %2
  br i1 %d, label %exit, label %loop
exit:
  %t = add i64 %s1, %flag1
  ret i64 %t
}

; A binary search goes either way equally often.
; CHECK-LABEL: @search
; CHECK:         select
; CHECK:         select
define ptr @search(ptr %0, i64 %1, i8 %2) {
  br label %loop
loop:
  %n = phi i64 [ %1, %3 ], [ %n1, %loop ]
  %p = phi ptr [ %0, %3 ], [ %p1, %loop ]
  %half = lshr i64 %n, 1
  %q = getelementptr i8, ptr %p, i64 %half
  %a = load i8, ptr %q
  %c = icmp slt i8 %a, %2
  %after = getelementptr i8, ptr %q, i64 1
  %rest = sub i64 %n, %half
  %n1 = select i1 %c, i64 %rest, i64 %half
  %p1 = select i1 %c, ptr %after, ptr %p
  %d = icmp eq i64 %n1, 0
  br i1 %d, label %exit, label %loop
exit:
  ret ptr %p1
}
