; RUN: llvm-as %s -o %t.bc && lamvil-bridge -verify -passes=dead-stores -emit=ll %t.bc -o - | FileCheck %s

declare void @may_exit()
declare i32 @reads_argument(ptr) nounwind willreturn memory(argmem: read)

; A larger store may overwrite several.
; CHECK-LABEL: @overwritten
; CHECK-NEXT:    [[P:%.*]] = getelementptr
; CHECK-NEXT:    store i64 2, ptr %0
; CHECK-NEXT:    store i32 3, ptr [[P]]
; CHECK-NEXT:    ret void
define void @overwritten(ptr %0) {
  %p = getelementptr i8, ptr %0, i64 4
  store i32 1, ptr %0
  store i32 1, ptr %p
  store i64 2, ptr %0
  store i32 3, ptr %p
  ret void
}

; Only a part is overwritten; volatile.
; CHECK-LABEL: @stays
; CHECK-COUNT-4: store
define void @stays(ptr %0, ptr %1) {
  store i32 1, ptr %0
  store i16 2, ptr %0
  store volatile i32 3, ptr %1
  store i32 4, ptr %1
  ret void
}

; What may read it between: a load, a call, and the caller if the call does not return.
; CHECK-LABEL: @is_read
; CHECK:         store i32 1, ptr %0
; CHECK-NEXT:    load i32, ptr %1
; CHECK-NEXT:    store i32 2, ptr %0
; CHECK-NEXT:    call i32 @reads_argument(ptr %0)
; CHECK-NEXT:    store i32 3, ptr %0
; CHECK-NEXT:    call void @may_exit()
; CHECK-NEXT:    store i32 5, ptr %0
define i32 @is_read(ptr %0, ptr %1) {
  store i32 1, ptr %0
  %x = load i32, ptr %1
  store i32 2, ptr %0
  %y = call i32 @reads_argument(ptr %0)
  store i32 3, ptr %0
  call void @may_exit()
  store i32 4, ptr %0
  store i32 5, ptr %0
  %z = add i32 %x, %y
  ret i32 %z
}

declare i32 @fill(ptr)
declare void @keep(ptr)
declare void @effect()
@g = external global ptr

; Only @fill can read the object, on one of the ways.
; CHECK-LABEL: @sunk(
; CHECK-NEXT:    [[A:%.*]] = alloca
; CHECK-NEXT:    br i1 %0
; CHECK:         call void @effect()
; CHECK-NEXT:    ret void
; CHECK:         store i32 %1, ptr [[A]]
; CHECK-NEXT:    call i32 @fill(ptr [[A]])
define void @sunk(i1 %0, i32 %1) {
  %a = alloca i32
  store i32 %1, ptr %a
  br i1 %0, label %fast, label %slow
fast:
  call void @effect()
  ret void
slow:
  %x = call i32 @fill(ptr %a)
  ret void
}

; Loads may read what @keep has the address of.
; CHECK-LABEL: @captured(
; CHECK:         call void @keep(
; CHECK-NEXT:    store i32 1,
; CHECK-NEXT:    [[P:%.*]] = load ptr, ptr @g
; CHECK:         [[X:%.*]] = load i32, ptr [[P]]
; CHECK-NEXT:    ret i32 [[X]]
define i32 @captured() {
  %a = alloca i32
  call void @keep(ptr %a)
  store i32 1, ptr %a
  %p = load ptr, ptr @g
  br label %next
next:
  %x = load i32, ptr %p
  store i32 2, ptr %a
  ret i32 %x
}

; A volatile store follows the first one, and the next iteration reads the other object.
; CHECK-LABEL: @kept(
; CHECK:         store i32 %1,
; CHECK-NEXT:    store volatile i32 2,
; CHECK:         load i32,
; CHECK-NEXT:    add i32
; CHECK-NEXT:    store i32
define void @kept(i1 %0, i32 %1) {
  %a = alloca i32
  %b = alloca i32
  store i32 0, ptr %b
  store i32 %1, ptr %a
  store volatile i32 2, ptr %a
  br i1 %0, label %loop, label %exit
loop:
  %x = load i32, ptr %b
  %y = add i32 %x, 1
  store i32 %y, ptr %b
  call void @effect()
  br i1 %0, label %loop, label %exit
exit:
  %z = load volatile i32, ptr %a
  ret void
}

; Both ways overwrite the first store, only one the second, and a loop may not end.
; CHECK-LABEL: @paths(
; CHECK-NEXT:    [[P:%.*]] = getelementptr
; CHECK-NEXT:    store i32 2, ptr [[P]]
; CHECK-NEXT:    br i1
; CHECK:         store i32 3, ptr %0
; CHECK:         store i64 4, ptr %0
; CHECK:         store i32 5, ptr %0
; CHECK-NEXT:    br label
; CHECK:         store i32 6, ptr %0
; CHECK-NEXT:    ret void
define void @paths(ptr %0, i1 %1) {
  %p = getelementptr i32, ptr %0, i64 1
  store i32 1, ptr %0
  store i32 2, ptr %p
  br i1 %1, label %a, label %b
a:
  store i32 3, ptr %0
  ret void
b:
  store i64 4, ptr %0
  br label %c
c:
  store i32 5, ptr %0
  br label %loop
loop:
  br i1 %1, label %loop, label %d
d:
  store i32 6, ptr %0
  ret void
}

; The load may read the first store, whatever type the memory has later.
; CHECK-LABEL: @other_type_later(
; CHECK-NEXT:    store float 2.000000e+00, ptr %0
; CHECK-NEXT:    load float, ptr %1
; CHECK-NEXT:    store i32 1, ptr %0
define float @other_type_later(ptr %0, ptr %1) {
  store float 2.0, ptr %0, !tbaa !3
  %v = load float, ptr %1, !tbaa !3
  store i32 1, ptr %0, !tbaa !4
  ret float %v
}
!0 = !{!"root"}
!1 = !{!"float", !0, i64 0}
!2 = !{!"int", !0, i64 0}
!3 = !{!1, !1, i64 0}
!4 = !{!2, !2, i64 0}
