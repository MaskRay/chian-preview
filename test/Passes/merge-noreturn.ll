; RUN: llvm-as %s -o %t.bc && lamvil-bridge -verify -passes=merge-noreturn -emit=ll %t.bc -o - | FileCheck %s
declare void @fail(ptr, i32) noreturn
declare void @other(ptr, i32) noreturn
declare void @use(i32)
declare i32 @personality(...)
@a = external global i32
@b = external global i32

; The two calls with the same arguments become one, whether these are constants, an argument or computed there.
; CHECK-LABEL: define void @merged(
; CHECK:         br i1 %0, label %[[A:.*]], label
; CHECK:         br i1 %1, label %[[A]], label
; CHECK:         br i1 %2, label %[[B:.*]], label
; CHECK:         br i1 %3, label %[[B]], label
; CHECK:       [[A]]:
; CHECK-NEXT:    call void @fail(ptr @a, i32 1)
; CHECK:       [[B]]:
; CHECK-NEXT:    [[X:%.*]] = add i32 %4, 1
; CHECK-NEXT:    [[Y:%.*]] = mul i32 [[X]], %4
; CHECK-NEXT:    call void @fail(ptr @a, i32 [[Y]])
; CHECK-NOT:     call
; CHECK:       }
define void @merged(i1 %0, i1 %1, i1 %2, i1 %3, i32 %4) {
  br i1 %0, label %f1, label %n1
n1:
  br i1 %1, label %f2, label %n2
n2:
  br i1 %2, label %f3, label %n3
n3:
  br i1 %3, label %f4, label %n4
n4:
  ret void
f1:
  call void @fail(ptr @a, i32 1)
  unreachable
f2:
  call void @fail(ptr @a, i32 1)
  unreachable
f3:
  %x = add i32 %4, 1
  %y = mul i32 %x, %4
  call void @fail(ptr @a, i32 %y)
  unreachable
f4:
  %z = add i32 %4, 1
  %w = mul i32 %z, %4
  call void @fail(ptr @a, i32 %w)
  unreachable
}

; Each differs from the first: another callee, argument, value of the block, flag, or one more op. The last is equal.
; CHECK-LABEL: define void @different(
; CHECK-NEXT:    switch i32 %0, label %[[F1:.*]] [
; CHECK:           i32 6, label %[[F1]]
; CHECK-COUNT-6: call void {{@fail|@other}}
; CHECK-NOT:     call
; CHECK:       }
define void @different(i32 %0, i32 %1) {
  switch i32 %0, label %f1 [ i32 1, label %f2
                             i32 2, label %f3
                             i32 3, label %f4
                             i32 4, label %f5
                             i32 5, label %f6
                             i32 6, label %f7 ]
f1:
  %x1 = add i32 %1, 1
  %y1 = sub i32 %1, 1
  call void @fail(ptr @a, i32 %x1)
  unreachable
f2:
  %x2 = add i32 %1, 1
  %y2 = sub i32 %1, 1
  call void @other(ptr @a, i32 %x2)
  unreachable
f3:
  %x3 = add i32 %1, 1
  %y3 = sub i32 %1, 1
  call void @fail(ptr @b, i32 %x3)
  unreachable
f4:
  %x4 = add i32 %1, 1
  %y4 = sub i32 %1, 1
  call void @fail(ptr @a, i32 %y4)
  unreachable
f5:
  %x5 = add nsw i32 %1, 1
  %y5 = sub i32 %1, 1
  call void @fail(ptr @a, i32 %x5)
  unreachable
f6:
  %x6 = add i32 %1, 1
  %y6 = sub i32 %1, 1
  call void @use(i32 %y6)
  call void @fail(ptr @a, i32 %x6)
  unreachable
f7:
  %x7 = add i32 %1, 1
  %y7 = sub i32 %1, 1
  call void @fail(ptr @a, i32 %x7)
  unreachable
}

; Neither way returns, so there is nothing to decide.
; CHECK-LABEL: define void @both(
; CHECK-NOT:     br
; CHECK:         call void @fail(ptr @a, i32 1)
; CHECK-NEXT:    unreachable
; CHECK-NEXT:  }
define void @both(i1 %0) {
  br i1 %0, label %f1, label %f2
f1:
  call void @fail(ptr @a, i32 1)
  unreachable
f2:
  call void @fail(ptr @a, i32 1)
  unreachable
}

; CHECK-LABEL: define void @landing_pads(
; CHECK:         invoke void @use(i32 1)
; CHECK-NEXT:        to label {{.*}} unwind label %[[PAD:.*]]
; CHECK:         invoke void @use(i32 2)
; CHECK-NEXT:        to label {{.*}} unwind label %[[PAD]]
; CHECK-COUNT-1: landingpad
; CHECK-NOT:     landingpad
; CHECK:       }
define void @landing_pads() personality ptr @personality {
  invoke void @use(i32 1) to label %n1 unwind label %p1
n1:
  invoke void @use(i32 2) to label %n2 unwind label %p2
n2:
  ret void
p1:
  %l1 = landingpad { ptr, i32 } catch ptr null
  %e1 = extractvalue { ptr, i32 } %l1, 1
  call void @fail(ptr @a, i32 %e1)
  unreachable
p2:
  %l2 = landingpad { ptr, i32 } catch ptr null
  %e2 = extractvalue { ptr, i32 } %l2, 1
  call void @fail(ptr @a, i32 %e2)
  unreachable
}
