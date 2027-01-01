; Calls that cannot reach an object of the frame can be jumps, also if the
; return is shared.
; RUN: lamvil-bridge -verify -passes=simplifycfg -emit=ll %s -o - | FileCheck %s

declare void @f()
declare i32 @g(i32)
declare void @keep(ptr)
declare void @look(ptr captures(none))
declare void @copy(ptr byval(i64))
declare void @seven(i32, i32, i32, i32, i32, i32, i32)

; Each path gets a return but %other, which does not return what its call did.
; CHECK-LABEL: @shared
; CHECK:         [[A:%.*]] = tail call i32 @g(i32 1)
; CHECK-NEXT:    ret i32 [[A]]
; CHECK:         [[B:%.*]] = tail call i32 @g(i32 2)
; CHECK-NEXT:    ret i32 [[B]]
; CHECK:         tail call i32 @g(i32 3)
; CHECK-NEXT:    br label
; CHECK:         [[R:%.*]] = phi i32 [ 0, {{.*}} ], [ 4, {{.*}} ]
; CHECK-NEXT:    ret i32 [[R]]
define i32 @shared(i32 %0) {
  switch i32 %0, label %exit [ i32 1, label %a
                               i32 2, label %b
                               i32 3, label %other ]
a:
  %a1 = call i32 @g(i32 1)
  br label %exit
b:
  %b1 = call i32 @g(i32 2)
  br label %exit
other:
  %c1 = call i32 @g(i32 3)
  br label %exit
exit:
  %r = phi i32 [ 0, %1 ], [ %a1, %a ], [ %b1, %b ], [ 4, %other ]
  ret i32 %r
}

; No use for a return of their own: arguments on the stack.
; CHECK-LABEL: @on_stack
; CHECK-COUNT-1: ret void
; CHECK:       }
define void @on_stack(i32 %0) {
  switch i32 %0, label %exit [ i32 1, label %a
                               i32 2, label %b ]
a:
  call void @seven(i32 1, i32 2, i32 3, i32 4, i32 5, i32 6, i32 7)
  br label %exit
b:
  %x = alloca i64
  call void @copy(ptr byval(i64) null)
  br label %exit
exit:
  ret void
}

; Once @keep has the address, any call can use it.
; CHECK-LABEL: @escape
; CHECK:         tail call void @f()
; CHECK-NEXT:    ret void
; CHECK:         {{^ *}}call void @look(ptr %{{.*}})
; CHECK-NEXT:    {{^ *}}tail call void @f()
; CHECK:         {{^ *}}call void @f()
; CHECK-NEXT:    {{^ *}}call void @keep(
; CHECK-NEXT:    {{^ *}}call void @f()
; CHECK:         {{^ *}}call void @f()
; CHECK-NEXT:    br label
define void @escape(i1 %0, i1 %1, i64 %2) {
  %x = alloca [2 x i64]
  br i1 %0, label %early, label %next
early:
  call void @f()
  br label %exit
next:
  %p = getelementptr i64, ptr %x, i64 %2
  call void @look(ptr %p)
  call void @f()
  br i1 %1, label %early, label %last
last:
  call void @f()
  call void @keep(ptr %p)
  call void @f()
  br i1 %1, label %more, label %exit
more:
  call void @f()
  br label %exit
exit:
  ret void
}

; The memory may keep the address.
; CHECK-LABEL: @store
; CHECK:         {{^ *}}call void @f()
define void @store(ptr %0) {
  %x = alloca i64
  store ptr %x, ptr %0
  call void @f()
  ret void
}

; longjmp returns to the frame of the function, so it has to stay.
; CHECK-LABEL: define i32 @calls_setjmp(
; CHECK-NOT:   tail call
; CHECK:       ret i32
declare i32 @_setjmp(ptr) returns_twice
define i32 @calls_setjmp(ptr %env, i32 %x) {
  %r = call i32 @_setjmp(ptr %env) returns_twice
  %s = call i32 @g(i32 %x)
  ret i32 %s
}
