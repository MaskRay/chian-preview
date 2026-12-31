; RUN: llvm-as %s -o %t.bc && lamvil-bridge -verify -passes=strength-reduction -emit=ll %t.bc -o - | FileCheck %s

declare void @use(i32)

; A sum of the product and something that does not change becomes one variable;
; if the product has another user, only the product does. A constant factor is
; cheap.
; CHECK-LABEL: @reduce
; CHECK:         [[STEP:%.*]] = mul i32 2, %1
; CHECK:         [[BACK:%.*]] = sub i32 0, [[STEP]]
; CHECK:       [[LOOP:.*]]: {{.*}}; preds = %[[LOOP]], %3
; CHECK-NEXT:    [[P:%.*]] = phi i32 [ {{.*}}, %3 ], [ [[P1:%.*]], %[[LOOP]] ]
; CHECK-NEXT:    [[Q:%.*]] = phi i32 [ {{.*}}, %3 ], [ [[Q1:%.*]], %[[LOOP]] ]
; CHECK-NEXT:    [[I:%.*]] = phi i32 [ %0, %3 ], [ [[J:%.*]], %[[LOOP]] ]
; CHECK-NEXT:    call void @use(i32 [[P]])
; CHECK-NEXT:    [[J]] = add i32 [[I]], 2
; CHECK-NEXT:    call void @use(i32 [[Q]])
; CHECK-NEXT:    [[Q5:%.*]] = add i32 [[Q]], 5
; CHECK-NEXT:    call void @use(i32 [[Q5]])
; CHECK-NEXT:    [[M:%.*]] = mul i32 [[J]], 100
; CHECK-NEXT:    call void @use(i32 [[M]])
; CHECK-NEXT:    icmp
; CHECK-NEXT:    [[Q1]] = add i32 [[Q]], [[STEP]]
; CHECK-NEXT:    [[P1]] = add i32 [[P]], [[BACK]]
define void @reduce(i32 %0, i32 %1, i32 %2) {
  br label %loop
loop:
  %i = phi i32 [ %0, %3 ], [ %j, %loop ]
  %m = mul nsw i32 %1, %i
  %s = sub nsw i32 %2, %m
  call void @use(i32 %s)
  %j = add i32 %i, 2
  %n = mul i32 %j, %1
  call void @use(i32 %n)
  %t = add i32 %n, 5
  call void @use(i32 %t)
  %k = mul i32 %j, 100
  call void @use(i32 %k)
  %c = icmp slt i32 %j, %2
  br i1 %c, label %loop, label %exit
exit:
  ret void
}

; The variable moves in each iteration, also if not every one uses the sum. A
; product that not every iteration computes stays.
; CHECK-LABEL: @conditional
; CHECK:         [[P:%.*]] = phi i32 [ %2, %3 ], [ [[P1:%.*]], %[[#]] ]
; CHECK:         mul i32 %{{.*}}, %2
; CHECK-NOT:     add i32 {{.*}}, %2
; CHECK:         [[P1]] = add i32 [[P]], %1
define i32 @conditional(ptr %0, i32 %1, i32 %2) {
  br label %loop
loop:
  %i = phi i32 [ 0, %3 ], [ %j, %latch ]
  %r = phi i32 [ 0, %3 ], [ %q, %latch ]
  %m = mul i32 %i, %1
  %x = load volatile i32, ptr %0
  %c = icmp eq i32 %x, 0
  br i1 %c, label %rare, label %latch
rare:
  %n = mul i32 %i, %2
  %s = add i32 %m, %2
  call void @use(i32 %n)
  br label %latch
latch:
  %q = phi i32 [ %r, %loop ], [ %s, %rare ]
  %j = add i32 %i, 1
  %d = icmp eq i32 %j, %1
  br i1 %d, label %exit, label %loop
exit:
  ret i32 %q
}

; Pointers that move with the counter are addressed with it. The counter gets 64
; bits, and overflows as before. Moves by three elements, or the other way, stay.
; CHECK-LABEL: @pointers
; CHECK:         [[START:%.*]] = sext i32 %3 to i64
; CHECK-NEXT:    [[BACK:%.*]] = sub i64 0, [[START]]
; CHECK-NEXT:    [[P0:%.*]] = getelementptr [4 x i8], ptr %0, i64 [[BACK]]
; CHECK-NEXT:    [[Q0:%.*]] = getelementptr i8, ptr %1, i64 [[BACK]]
; CHECK-NEXT:    br label %[[LOOP:.*]]
; CHECK:       [[LOOP]]:
; CHECK:         [[I:%.*]] = phi i64 [ [[START]], %4 ], [ [[NEXT:%.*]], %[[LOOP]] ]
; CHECK-NEXT:    [[R:%.*]] = phi ptr [ %2, %4 ]
; CHECK-NEXT:    [[S:%.*]] = phi ptr [ %2, %4 ]
; CHECK-DAG:     [[LOW:%.*]] = trunc i64 [[I]] to i32
; CHECK-DAG:     [[P:%.*]] = getelementptr [4 x i8], ptr [[P0]], i64 [[I]]
; CHECK-DAG:     [[Q:%.*]] = getelementptr i8, ptr [[Q0]], i64 [[I]]
; CHECK:         store i32 [[LOW]], ptr [[P]], align 4
; CHECK-NEXT:    store i32 0, ptr [[Q]], align 1
; CHECK:         [[NEXT]] = add i64 [[I]], 2
; CHECK-NEXT:    [[LOW1:%.*]] = trunc i64 [[NEXT]] to i32
; CHECK:         icmp ne i32 [[LOW1]], 1
define void @pointers(ptr %0, ptr %1, ptr %2, i32 %3) {
  br label %loop
loop:
  %i = phi i32 [ %3, %4 ], [ %j, %loop ]
  %p = phi ptr [ %0, %4 ], [ %p1, %loop ]
  %q = phi ptr [ %1, %4 ], [ %q1, %loop ]
  %r = phi ptr [ %2, %4 ], [ %r1, %loop ]
  %s = phi ptr [ %2, %4 ], [ %s1, %loop ]
  store i32 %i, ptr %p
  store i32 0, ptr %q, align 1
  store i32 0, ptr %r
  store i32 0, ptr %s
  %p1 = getelementptr i32, ptr %p, i64 2
  %q1 = getelementptr i8, ptr %q, i64 2
  %r1 = getelementptr i32, ptr %r, i64 3
  %s1 = getelementptr i32, ptr %s, i64 -2
  %j = add i32 %i, 2
  %c = icmp ne i32 %j, 1
  br i1 %c, label %loop, label %exit
exit:
  ret void
}

; The product with a stride becomes a pointer to which each iteration adds.
; CHECK-LABEL: @stride
; CHECK:       [[STEP:%.*]] = mul i64 %2, 8
; CHECK:       [[P:%.*]] = phi ptr
; CHECK-NEXT:  phi i64
; CHECK-NOT:   mul
; CHECK:       load double, ptr [[P]]
; CHECK:       getelementptr i8, ptr [[P]], i64 [[STEP]]
define double @stride(ptr %0, i64 %1, i64 %2, i64 %3) {
  br label %h
h:
  %i = phi i64 [ 0, %4 ], [ %n, %h ]
  %s = phi double [ 0.0, %4 ], [ %t, %h ]
  %m = mul nsw i64 %i, %2
  %a = add nsw i64 %m, %1
  %p = getelementptr inbounds double, ptr %0, i64 %a
  %v = load double, ptr %p
  %t = fadd double %s, %v
  %n = add nuw nsw i64 %i, 1
  %c = icmp slt i64 %n, %3
  br i1 %c, label %h, label %e
e:
  ret double %t
}

; What does not change is added before the loop; the neighbours share it.
; CHECK-LABEL: @neighbours
; CHECK:       [[B:%.*]] = getelementptr {{.*}}, ptr %0, i64 %1
; CHECK-NEXT:  br label
; CHECK:       [[P:%.*]] = getelementptr {{.*}}, ptr [[B]], i64 [[I:%.*]]
; CHECK-NEXT:  load double, ptr [[P]]
; CHECK:       [[Q:%.*]] = getelementptr {{.*}}, ptr [[B]], i64 [[I]]
; CHECK-NEXT:  [[R:%.*]] = getelementptr i8, ptr [[Q]], i64 8
; CHECK-NEXT:  load double, ptr [[R]]
define double @neighbours(ptr %0, i64 %1, i64 %2) {
  br label %h
h:
  %i = phi i64 [ 0, %3 ], [ %n, %h ]
  %s = phi double [ 0.0, %3 ], [ %t, %h ]
  %a = add nsw i64 %i, %1
  %p = getelementptr inbounds double, ptr %0, i64 %a
  %v = load double, ptr %p
  %n = add nuw nsw i64 %i, 1
  %b = add nsw i64 %n, %1
  %q = getelementptr inbounds double, ptr %0, i64 %b
  %w = load double, ptr %q
  %d = fsub double %v, %w
  %t = fadd double %s, %d
  %c = icmp slt i64 %n, %2
  br i1 %c, label %h, label %e
e:
  ret double %t
}

; The product may wrap, so its phi is as narrow and is extended in the loop.
; CHECK-LABEL: @narrow
; CHECK:       [[M:%.*]] = phi i32 [ 0, %3 ], [ [[N:%.*]], %4 ]
; CHECK:       sext i32 [[M]] to i64
; CHECK:       [[N]] = add i32 [[M]], %1
define i32 @narrow(ptr %0, i32 %1, i32 %2) {
  br label %h
h:
  %i = phi i32 [ 0, %3 ], [ %n, %h ]
  %m = mul i32 %i, %1
  %x = sext i32 %m to i64
  %p = getelementptr inbounds i32, ptr %0, i64 %x
  store i32 %i, ptr %p
  %n = add nsw i32 %i, 1
  %c = icmp slt i32 %n, %2
  br i1 %c, label %h, label %e
e:
  ret i32 0
}

; The test takes the new value of the counter, unless that may have wrapped.
; CHECK-LABEL: @next
; CHECK:       [[N:%.*]] = add nuw nsw i32 {{.*}}, 1
; CHECK-NEXT:  icmp slt i32 [[N]], 8
; CHECK-LABEL: @wrapped
; CHECK:       [[I:%.*]] = phi i32
; CHECK:       icmp slt i32 [[I]], 7
define void @next(ptr %0) {
  br label %h
h:
  %i = phi i32 [ 0, %1 ], [ %n, %h ]
  store volatile i32 %i, ptr %0
  %n = add nuw nsw i32 %i, 1
  %c = icmp slt i32 %i, 7
  br i1 %c, label %h, label %e
e:
  ret void
}
define void @wrapped(ptr %0, i32 %1) {
  br label %h
h:
  %i = phi i32 [ %1, %2 ], [ %n, %h ]
  store volatile i32 %i, ptr %0
  %n = add nsw i32 %i, 1
  %c = icmp slt i32 %i, 7
  br i1 %c, label %h, label %e
e:
  ret void
}

; A row of 164 bytes needs a multiplication and one of 16 a shift, but addresses can have a factor of 8.
; CHECK-LABEL: @row
; CHECK:       [[P:%.*]] = phi ptr [ %{{.*}}, %{{.*}} ], [ [[P1:%.*]], %{{.*}} ]
; CHECK:       [[Q:%.*]] = phi ptr [ %{{.*}}, %{{.*}} ], [ [[Q1:%.*]], %{{.*}} ]
; CHECK:       load volatile i32, ptr [[P]]
; CHECK:       store volatile i32 %{{.*}}, ptr [[Q]]
; CHECK:       getelementptr inbounds [8 x i8], ptr %1, i64 %{{.*}}
; CHECK-DAG:   [[P1]] = getelementptr i8, ptr [[P]], i64 164
; CHECK-DAG:   [[Q1]] = getelementptr i8, ptr [[Q]], i64 16
define void @row(ptr %0, ptr %1, i64 %2, i64 %3) {
  br label %h
h:
  %i = phi i64 [ 1, %4 ], [ %n, %h ]
  %r = getelementptr inbounds [41 x i32], ptr %0, i64 %i
  %p = getelementptr inbounds i32, ptr %r, i64 %2
  %v = load volatile i32, ptr %p
  %q = getelementptr inbounds [4 x i32], ptr %1, i64 %i
  store volatile i32 %v, ptr %q
  %s = getelementptr inbounds [2 x i32], ptr %1, i64 %i
  store volatile i32 %v, ptr %s
  %n = add nuw nsw i64 %i, 1
  %c = icmp slt i64 %n, %3
  br i1 %c, label %h, label %e
e:
  ret void
}

; %j is %i plus the difference of their starts, which goes into the address. %k has another step.
; CHECK-LABEL: @counters
; CHECK:         [[D:%.*]] = sub i64 %1, %2
; CHECK-NEXT:    [[B:%.*]] = getelementptr i8, ptr %0, i64 [[D]]
; CHECK:         [[I:%.*]] = phi i64 [ %2,
; CHECK-NEXT:    [[K:%.*]] = phi i64 [ 0,
; CHECK-NEXT:    [[P:%.*]] = getelementptr i8, ptr [[B]], i64 [[I]]
; CHECK-NEXT:    store volatile i8 1, ptr [[P]]
; CHECK-NEXT:    [[Q:%.*]] = getelementptr i8, ptr %0, i64 [[K]]
define void @counters(ptr %0, i64 %1, i64 %2, i64 %3) {
  br label %h
h:
  %i = phi i64 [ %2, %4 ], [ %in, %h ]
  %j = phi i64 [ %1, %4 ], [ %jn, %h ]
  %k = phi i64 [ 0, %4 ], [ %kn, %h ]
  %p = getelementptr i8, ptr %0, i64 %j
  store volatile i8 1, ptr %p
  %q = getelementptr i8, ptr %0, i64 %k
  store volatile i8 2, ptr %q
  %in = add i64 %i, 1
  %jn = add i64 %j, 1
  %kn = add i64 %k, 2
  %c = icmp ult i64 %in, %3
  br i1 %c, label %h, label %e
e:
  ret void
}

; A block that runs in all iterations but one is as good as one that always
; runs. One that another condition skips is not.
; CHECK-LABEL: @but_one
; CHECK:         [[P:%.*]] = phi ptr [ {{.*}} ], [ [[NEXT:%.*]], %{{.*}} ]
; CHECK:         icmp eq i64 %2,
; CHECK-NOT:     getelementptr
; CHECK:         load i64, ptr [[P]]
; CHECK:         icmp ne i64 %{{.*}}, 0
; CHECK:         getelementptr {{.*}}[24 x i8]
; CHECK:         [[NEXT]] = getelementptr {{.*}}ptr [[P]], i64 16
define void @but_one(ptr %0, ptr %1, i64 %2, i64 %3) {
  br label %loop
loop:
  %i = phi i64 [ 0, %4 ], [ %i1, %latch ]
  %same = icmp eq i64 %2, %i
  br i1 %same, label %latch, label %other
other:
  %p = getelementptr [16 x i8], ptr %0, i64 %i
  %x = load i64, ptr %p
  %d = icmp ne i64 %x, 0
  br i1 %d, label %rare, label %latch
rare:
  %q = getelementptr [24 x i8], ptr %1, i64 %i
  store i64 %x, ptr %q
  br label %latch
latch:
  %i1 = add nuw nsw i64 %i, 1
  %c = icmp slt i64 %i1, %3
  br i1 %c, label %loop, label %exit
exit:
  ret void
}

; Debug records follow what takes the place of a variable: the wide counter, and an address that is computed in front
; of them.
; CHECK-LABEL: @variables
; CHECK:         [[I:%.*]] = phi i64 [ 0, {{.*}} ]
; CHECK-NEXT:    [[P:%.*]] = getelementptr [4 x i8], ptr %0, i64 [[I]]
; CHECK-NEXT:    #dbg_value(i64 [[I]], ![[VI:[0-9]+]], !DIExpression(),
; CHECK-NEXT:    #dbg_value(ptr [[P]], ![[VP:[0-9]+]], !DIExpression(),
define void @variables(ptr %0, i32 %1) !dbg !4 {
  br label %loop
loop:
  %i = phi i32 [ 0, %2 ], [ %j, %loop ]
  %p = phi ptr [ %0, %2 ], [ %q, %loop ]
    #dbg_value(i32 %i, !6, !DIExpression(), !5)
    #dbg_value(ptr %p, !7, !DIExpression(), !5)
  call void @use(i32 %i)
  store i32 %i, ptr %p
  %j = add nsw i32 %i, 1
  %q = getelementptr inbounds i8, ptr %p, i64 4
  %c = icmp slt i32 %j, %1
  br i1 %c, label %loop, label %exit
exit:
  ret void
}

!llvm.module.flags = !{!0}
!llvm.dbg.cu = !{!1}
!0 = !{i32 2, !"Debug Info Version", i32 3}
!1 = distinct !DICompileUnit(language: DW_LANG_C11, file: !2, emissionKind: FullDebug)
!2 = !DIFile(filename: "a.c", directory: "/")
!3 = !DISubroutineType(types: !{null})
!4 = distinct !DISubprogram(name: "variables", file: !2, line: 1, type: !3, unit: !1, spFlags: DISPFlagDefinition)
!5 = !DILocation(line: 1, scope: !4)
!6 = !DILocalVariable(name: "i", scope: !4, file: !2, line: 1, type: !8)
!7 = !DILocalVariable(name: "p", scope: !4, file: !2, line: 1, type: !9)
!8 = !DIBasicType(name: "int", size: 32, encoding: DW_ATE_signed)
!9 = !DIBasicType(name: "long", size: 64, encoding: DW_ATE_signed)
