; RUN: llvm-as %s -o %t.bc && lamvil-bridge -verify -passes=expand-strcmp -emit=ll %t.bc -o - | FileCheck %s

@ab = private constant [3 x i8] c"ab\00"
@long = private constant [5 x i8] c"long\00"

declare i32 @strcmp(ptr, ptr)
declare i32 @strncmp(ptr, ptr, i64)

; The constant may be on either side.
; CHECK-LABEL: @equal
; CHECK-NEXT:    [[A:%.*]] = load i8, ptr %0
; CHECK-NEXT:    [[C:%.*]] = icmp ne i8 [[A]], 97
; CHECK-NEXT:    br i1 [[C]], label %[[END:.*]], label
; CHECK:       [[END]]:
; CHECK-NEXT:    [[P:%.*]] = phi i1 [ true, {{.*}} ], [ true, {{.*}} ], [ [[N:%.*]], {{.*}} ]
; CHECK-NEXT:    xor i1 [[P]], true
; CHECK:         icmp ne i8 {{.*}}, 98
; CHECK:         [[N]] = icmp ne i8 {{.*}}, 0
define i1 @equal(ptr %0) {
  %x = call i32 @strcmp(ptr @ab, ptr %0)
  %c = icmp eq i32 %x, 0
  ret i1 %c
}

; Only one byte counts.
; CHECK-LABEL: @prefix
; CHECK-NEXT:    [[A:%.*]] = load i8, ptr %0
; CHECK-NEXT:    [[C:%.*]] = icmp ne i8 [[A]], 108
; CHECK-NEXT:    br label
; CHECK:         [[P:%.*]] = phi i1 [ [[C]], {{.*}} ]
; CHECK-NEXT:    ret i1 [[P]]
define i1 @prefix(ptr %0) {
  %x = call i32 @strncmp(ptr %0, ptr @long, i64 1)
  %c = icmp ne i32 %x, 0
  ret i1 %c
}

; Too long, no bytes, the order matters, no constant.
; CHECK-LABEL: @keep
; CHECK-COUNT-4: call i32 @str
define void @keep(ptr %0, ptr %1, i1 %2) {
  %x = call i32 @strcmp(ptr %0, ptr @long)
  %a = icmp eq i32 %x, 0
  %y = call i32 @strncmp(ptr %0, ptr @ab, i64 0)
  %b = icmp eq i32 %y, 0
  %z = call i32 @strcmp(ptr %0, ptr @ab)
  %c = icmp slt i32 %z, 0
  %w = call i32 @strcmp(ptr %0, ptr %1)
  %d = icmp eq i32 %w, 0
  ret void
}
