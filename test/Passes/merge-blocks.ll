; RUN: lamvil-bridge -verify -passes=merge-blocks -emit=ll %s -o - | FileCheck %s
; RUN: lamvil-bridge -verify -passes=merge-blocks -emit=bc %s -o %t.1 && opt -passes=verify -S %t.1 | FileCheck %s --check-prefix=DEBUG
declare void @fail(ptr, i32) noreturn
declare void @other(ptr, i32) noreturn
declare void @use(i32)
declare i32 @personality(...)
@a = external global i32
@b = external global i32
declare void @fa()
declare void @fb()
declare void @fc()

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

; Arms with the same ops that go to the same place, with the same inputs of its phis. Two arms return.
; CHECK-LABEL: define i32 @arms(
; CHECK-NEXT:    switch i32 %0, label %[[END:.*]] [
; CHECK-NEXT:      i32 1, label %[[A1:.*]]
; CHECK-NEXT:      i32 2, label %[[A1]]
; CHECK-NEXT:      i32 3, label %[[A3:.*]]
; CHECK-NEXT:      i32 4, label %[[A4:.*]]
; CHECK-NEXT:      i32 5, label %[[R:.*]]
; CHECK-NEXT:      i32 6, label %[[R]]
; CHECK-NEXT:    ]
; CHECK:       [[A1]]:
; CHECK-NEXT:    [[X1:%.*]] = add i32 %1, 1
; CHECK-NEXT:    call void @use(i32 [[X1]])
; CHECK-NEXT:    br label %[[END]]
; CHECK:       [[A3]]:
; CHECK-NEXT:    [[X3:%.*]] = add i32 %1, 1
; CHECK:       [[A4]]:
; CHECK-NEXT:    [[X4:%.*]] = add i32 %1, 1
; CHECK:       [[R]]:
; CHECK-NEXT:    [[X5:%.*]] = add i32 %1, 5
; CHECK-NEXT:    ret i32 [[X5]]
; CHECK:       [[END]]:
; CHECK-NEXT:    phi i32 [ 0, %2 ], [ [[X1]], %[[A1]] ], [ [[X4]], %[[A4]] ], [ 7, %[[A3]] ]
; CHECK-NEXT:    phi i32 [ 0, %2 ], [ 1, %[[A1]] ], [ 2, %[[A4]] ], [ 1, %[[A3]] ]
define i32 @arms(i32 %0, i32 %1) {
  switch i32 %0, label %end [ i32 1, label %a1
                              i32 2, label %a2
                              i32 3, label %a3
                              i32 4, label %a4
                              i32 5, label %r1
                              i32 6, label %r2 ]
a1:
  %x1 = add i32 %1, 1
  call void @use(i32 %x1)
  br label %end
a2:
  %x2 = add i32 %1, 1
  call void @use(i32 %x2)
  br label %end
a3:
  %x3 = add i32 %1, 1
  call void @use(i32 %x3)
  br label %end
a4:
  %x4 = add i32 %1, 1
  call void @use(i32 %x4)
  br label %end
r1:
  %x5 = add i32 %1, 5
  ret i32 %x5
r2:
  %x6 = add i32 %1, 5
  ret i32 %x6
end:
  %p = phi i32 [ 0, %2 ], [ %x1, %a1 ], [ %x2, %a2 ], [ 7, %a3 ], [ %x4, %a4 ]
  %q = phi i32 [ 0, %2 ], [ 1, %a1 ], [ 1, %a2 ], [ 1, %a3 ], [ 2, %a4 ]
  %r = add i32 %p, %q
  ret i32 %r
}

; The loop reads %x, which the block in front of it computes, not that of the block at its end.
; CHECK-LABEL: define void @loop(
; CHECK-COUNT-2: add i32 %0, 1
; CHECK:       }
define void @loop(i32 %0, i1 %1) {
  br label %front
front:
  %x = add i32 %0, 1
  br label %loop
loop:
  call void @use(i32 %x)
  br i1 %1, label %latch, label %end
latch:
  %y = add i32 %0, 1
  br label %loop
end:
  ret void
}

; What a variable has in one of the blocks is not known in the merged one.
; DEBUG-LABEL: define void @variables(
; DEBUG-NEXT:    #dbg_value(i32 0, ![[X:[0-9]+]],
; DEBUG:         #dbg_label(
; DEBUG-NEXT:    #dbg_value(i32 poison, ![[X]],
; DEBUG-NEXT:    #dbg_value(i32 poison, ![[Y:[0-9]+]],
; DEBUG-NEXT:    #dbg_value(i32 poison, ![[Z:[0-9]+]],
; DEBUG-NEXT:    call void @use(i32 1)
; DEBUG-NEXT:    call void @fail(ptr @a, i32 1)
; DEBUG-NEXT:    unreachable
; DEBUG:         !DILocalVariable(name: "x"
define void @variables(i1 %0, i1 %1) !dbg !7 {
    #dbg_value(i32 0, !9, !DIExpression(), !8)
  br i1 %0, label %f1, label %n1
n1:
  br i1 %1, label %f2, label %n2
n2:
  ret void
f1:
    #dbg_value(i32 1, !9, !DIExpression(), !8)
    #dbg_label(!12, !8)
  call void @use(i32 1)
    #dbg_value(i32 3, !10, !DIExpression(), !8)
  call void @fail(ptr @a, i32 1)
  unreachable
f2:
  call void @use(i32 1)
    #dbg_value(i32 2, !11, !DIExpression(), !8)
  call void @fail(ptr @a, i32 1)
  unreachable
}

; The order of the merges, which the phi shows, does not depend on the numbers of the callees.
; CHECK-LABEL: define i32 @order(
; CHECK:         phi i32 [ 3, {{.*}} ], [ 2, {{.*}} ], [ 1, {{.*}} ]
define i32 @order(i32 %x) {
  switch i32 %x, label %a1 [
    i32 1, label %b1
    i32 2, label %c1
    i32 3, label %a2
    i32 4, label %b2
    i32 5, label %c2
  ]
a1:
  call void @fa()
  br label %end
b1:
  call void @fb()
  br label %end
c1:
  call void @fc()
  br label %end
a2:
  call void @fa()
  br label %end
b2:
  call void @fb()
  br label %end
c2:
  call void @fc()
  br label %end
end:
  %r = phi i32 [ 1, %a2 ], [ 2, %b2 ], [ 3, %c2 ], [ 1, %a1 ], [ 2, %b1 ], [ 3, %c1 ]
  ret i32 %r
}
; CHECK-LABEL: define i32 @other_callees(
; CHECK:         phi i32 [ 3, {{.*}} ], [ 2, {{.*}} ], [ 1, {{.*}} ]
define i32 @other_callees(i32 %x) {
  switch i32 %x, label %a1 [
    i32 1, label %b1
    i32 2, label %c1
    i32 3, label %a2
    i32 4, label %b2
    i32 5, label %c2
  ]
a1:
  call void @fb()
  br label %end
b1:
  call void @fc()
  br label %end
c1:
  call void @fa()
  br label %end
a2:
  call void @fb()
  br label %end
b2:
  call void @fc()
  br label %end
c2:
  call void @fa()
  br label %end
end:
  %r = phi i32 [ 1, %a2 ], [ 2, %b2 ], [ 3, %c2 ], [ 1, %a1 ], [ 2, %b1 ], [ 3, %c1 ]
  ret i32 %r
}

!llvm.dbg.cu = !{!5}
!llvm.module.flags = !{!0}
!0 = !{i32 2, !"Debug Info Version", i32 3}
!1 = !DIFile(filename: "a.c", directory: "/")
!2 = !DIBasicType(name: "int", size: 32, encoding: DW_ATE_signed)
!3 = !DISubroutineType(types: !4)
!4 = !{null}
!5 = distinct !DICompileUnit(language: DW_LANG_C11, file: !1, emissionKind: FullDebug)
!7 = distinct !DISubprogram(name: "variables", file: !1, line: 1, type: !3, unit: !5, spFlags: DISPFlagDefinition)
!8 = !DILocation(line: 1, scope: !7)
!9 = !DILocalVariable(name: "x", scope: !7, file: !1, line: 1, type: !2)
!10 = !DILocalVariable(name: "y", scope: !7, file: !1, line: 1, type: !2)
!11 = !DILocalVariable(name: "z", scope: !7, file: !1, line: 1, type: !2)
!12 = !DILabel(scope: !7, name: "stop", file: !1, line: 1)
