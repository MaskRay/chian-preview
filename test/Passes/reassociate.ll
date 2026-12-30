; RUN: llvm-as %s -o %t.bc && lamvil-bridge -verify -passes=reassociate -emit=ll %t.bc -o - | FileCheck %s

; What is ready last is added last.
; CHECK-LABEL: @late
; CHECK:       [[M:%.*]] = mul i32 %0, %1
; CHECK-NEXT:  [[C:%.*]] = add i32 %2, %3
; CHECK-NEXT:  [[X:%.*]] = add i32 [[C]], 7
; CHECK-NEXT:  [[R:%.*]] = add i32 [[X]], [[M]]
; CHECK-NEXT:  ret i32 [[R]]
define i32 @late(i32 %0, i32 %1, i32 %2, i32 %3) {
  %m = mul i32 %0, %1
  %a = add nsw i32 %m, 7
  %b = add nsw i32 %2, %a
  %r = add nsw i32 %b, %3
  ret i32 %r
}

; Operands that are ready at the same time make a tree.
; CHECK-LABEL: @tree
; CHECK:       [[M:%.*]] = mul i32 %0, %1
; CHECK-NEXT:  [[A:%.*]] = xor i32 %0, %1
; CHECK-NEXT:  [[B:%.*]] = xor i32 %2, %3
; CHECK-NEXT:  [[C:%.*]] = xor i32 [[A]], [[B]]
; CHECK-NEXT:  [[R:%.*]] = xor i32 [[C]], [[M]]
; CHECK-NEXT:  ret i32 [[R]]
define i32 @tree(i32 %0, i32 %1, i32 %2, i32 %3) {
  %m = mul i32 %0, %1
  %a = xor i32 %m, %0
  %b = xor i32 %a, %1
  %c = xor i32 %b, %2
  %r = xor i32 %c, %3
  ret i32 %r
}

; No order is shorter; two users; a rotation.
; CHECK-LABEL: @keep
; CHECK:       [[A:%.*]] = xor i32 %0, %1
; CHECK-NEXT:  [[B:%.*]] = xor i32 [[A]], %2
; CHECK-NEXT:  [[M:%.*]] = mul i32 [[B]], %1
; CHECK-NEXT:  [[C:%.*]] = add i32 [[M]], %0
; CHECK-NEXT:  [[D:%.*]] = add i32 [[C]], %1
; CHECK-NEXT:  [[E:%.*]] = xor i32 [[C]], [[D]]
; CHECK-NEXT:  [[L:%.*]] = shl i32 [[E]], 5
; CHECK-NEXT:  [[H:%.*]] = lshr i32 [[E]], 27
; CHECK-NEXT:  [[O:%.*]] = or i32 [[L]], [[H]]
; CHECK-NEXT:  [[R:%.*]] = or i32 [[O]], %2
; CHECK-NEXT:  ret i32 [[R]]
define i32 @keep(i32 %0, i32 %1, i32 %2) {
  %a = xor i32 %0, %1
  %b = xor i32 %a, %2
  %m = mul i32 %b, %1
  %c = add i32 %m, %0
  %d = add i32 %c, %1
  %e = xor i32 %c, %d
  %l = shl i32 %e, 5
  %h = lshr i32 %e, 27
  %o = or i32 %l, %h
  %r = or i32 %o, %2
  ret i32 %r
}

; The previous iteration computes %s late and %i early, and stores what the load of @g reads.
; CHECK-LABEL: @carried
; CHECK:       [[S:%.*]] = phi i64
; CHECK-NEXT:  [[I:%.*]] = phi i64
; CHECK-NEXT:  [[P:%.*]] = getelementptr
; CHECK-NEXT:  [[V:%.*]] = load i64, ptr [[P]]
; CHECK-NEXT:  [[G:%.*]] = load i64, ptr @g
; CHECK-NEXT:  [[X:%.*]] = add i64 [[I]], [[V]]
; CHECK-NEXT:  [[Y:%.*]] = add i64 [[X]], [[G]]
; CHECK-NEXT:  store i64 [[Y]], ptr @g
; CHECK-NEXT:  [[A:%.*]] = add i64 [[I]], [[S]]
; CHECK-NEXT:  = add i64 [[Y]], [[A]]
@g = global i64 0
define i64 @carried(ptr %0, i64 %1) {
entry:
  br label %loop
loop:
  %s = phi i64 [ 0, %entry ], [ %s3, %loop ]
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %p = getelementptr i64, ptr %0, i64 %i
  %v = load i64, ptr %p
  %g = load i64, ptr @g
  %x = add i64 %g, %v
  %y = add i64 %x, %i
  store i64 %y, ptr @g
  %s1 = add i64 %s, %y
  %s2 = add i64 %s1, %i
  %s3 = mul i64 %s2, 3
  %next = add i64 %i, 1
  %c = icmp ult i64 %next, %1
  br i1 %c, label %loop, label %exit
exit:
  ret i64 %s3
}
