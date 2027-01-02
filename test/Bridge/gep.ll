; A GEP becomes byte offsets and scaled indices, in the order of its indices.
; RUN: lamvil-bridge -verify -bisect-limit=0 -emit=ll %s -o - | FileCheck %s

target datalayout = "e-i64:64"
%s = type { i32, [3 x { i16, i64 }] }

; CHECK-LABEL: @f
; CHECK-NEXT: [[A:%.*]] = getelementptr inbounds [56 x i8], ptr %0, i64 %1
; CHECK-NEXT: [[B:%.*]] = getelementptr inbounds i8, ptr [[A]], i64 8
; CHECK-NEXT: [[C:%.*]] = getelementptr inbounds [16 x i8], ptr [[B]], i64 %1
; CHECK-NEXT: [[D:%.*]] = getelementptr inbounds i8, ptr [[C]], i64 8
; CHECK-NEXT: ret ptr [[D]]
define ptr @f(ptr %0, i64 %1) {
  %3 = getelementptr inbounds %s, ptr %0, i64 %1, i32 1, i64 %1, i32 1
  ret ptr %3
}

; CHECK-LABEL: @narrow_index
; CHECK-NEXT: [[A:%.*]] = sext i32 %1 to i64
; CHECK-NEXT: [[B:%.*]] = getelementptr [8 x i8], ptr %0, i64 [[A]]
; CHECK-NEXT: ret ptr [[B]]
define ptr @narrow_index(ptr %0, i32 %1) {
  %3 = getelementptr ptr, ptr %0, i32 %1
  ret ptr %3
}

; CHECK-LABEL: @zero
; CHECK-NEXT: ret ptr %0
define ptr @zero(ptr %0) {
  %2 = getelementptr %s, ptr %0, i64 0, i32 0
  ret ptr %2
}

; The offsets do not fit in one 64-bit integer.
; CHECK-LABEL: @overflow
; CHECK-NEXT: [[A:%.*]] = getelementptr i8, ptr %0, i64 9223372036854775807
; CHECK-NEXT: [[B:%.*]] = getelementptr i8, ptr [[A]], i64 9223372036854775807
; CHECK-NEXT: ret ptr [[B]]
define ptr @overflow(ptr %0) {
  %2 = getelementptr [0 x i8], ptr %0, i64 0, i64 9223372036854775807
  %3 = getelementptr i8, ptr %2, i64 9223372036854775807
  ret ptr %3
}

; An or whose operands have no bit in common is a sum.
; CHECK-LABEL: define i32 @disjoint(
; CHECK: add nuw nsw i32 %0, 3
define i32 @disjoint(i32 %0) {
  %2 = or disjoint i32 %0, 3
  ret i32 %2
}
