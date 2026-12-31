; RUN: llvm-as %s -o %t.bc && lamvil-bridge -verify -passes=merge-accesses -emit=ll %t.bc -o - | FileCheck %s

; Constants, also from the highest address to the lowest; zeros can be more than
; 8 bytes.
; CHECK-LABEL: @constants
; CHECK-NEXT:    [[A:%.*]] = getelementptr i8, ptr %0, i64 4
; CHECK-NEXT:    store i32 1684234849, ptr [[A]], align 1
; CHECK-NEXT:    call void @use(i32 0)
; CHECK-NEXT:    store [16 x i8] zeroinitializer, ptr %0, align 8
define void @constants(ptr %0) {
  %a = getelementptr i8, ptr %0, i64 4
  %b = getelementptr i8, ptr %0, i64 5
  %c = getelementptr i8, ptr %0, i64 6
  store i16 25699, ptr %c, align 1
  store i8 98, ptr %b, align 1
  store i8 97, ptr %a, align 1
  call void @use(i32 0)
  %d = getelementptr i64, ptr %0, i64 1
  store i64 0, ptr %0, align 8
  store ptr null, ptr %d, align 8
  ret void
}

; What was loaded from neighbours before the first store. Not in the other
; order.
; CHECK-LABEL: @copies
; CHECK:         [[V:%.*]] = load i64, ptr %1, align 4
; CHECK-NEXT:    store i64 [[V]], ptr %0, align 4
; CHECK-COUNT-2: load i32
; CHECK-COUNT-2: store i32
; CHECK-NEXT:    ret void
define void @copies(ptr %0, ptr %1) {
  %p = getelementptr i32, ptr %0, i64 1
  %q = getelementptr i32, ptr %1, i64 1
  %a = load float, ptr %1, align 4
  %b = load i32, ptr %q, align 4
  store float %a, ptr %0, align 4
  store i32 %b, ptr %p, align 4
  %c = load i32, ptr %1, align 4
  %d = load i32, ptr %q, align 4
  store i32 %d, ptr %0, align 4
  store i32 %c, ptr %p, align 4
  ret void
}

; The second load may read what the first store wrote.
; CHECK-LABEL: @overlap
; CHECK-COUNT-2: store i32
define void @overlap(ptr %0, ptr %1) {
  %p = getelementptr i32, ptr %0, i64 1
  %q = getelementptr i32, ptr %1, i64 1
  %a = load i32, ptr %1, align 4
  store i32 %a, ptr %0, align 4
  %b = load i32, ptr %q, align 4
  store i32 %b, ptr %p, align 4
  ret void
}

; A number in parts, in both orders.
; CHECK-LABEL: @parts
; CHECK:         [[L:%.*]] = lshr i64 %1, 16
; CHECK-NEXT:    [[T:%.*]] = trunc i64 [[L]] to i32
; CHECK-NEXT:    store i32 [[T]], ptr %0, align 1
; CHECK-NEXT:    call void @use(i32 0)
; CHECK:         [[U:%.*]] = trunc i64 %1 to i16
; CHECK-NEXT:    [[S:%.*]] = call i16 @llvm.fshl.i16(i16 [[U]], i16 [[U]], i16 8)
; CHECK-NEXT:    store i16 [[S]], ptr %0, align 1
define void @parts(ptr %0, i64 %1) {
  %p = getelementptr i8, ptr %0, i64 2
  %a = lshr i64 %1, 16
  %b = trunc i64 %a to i16
  %c = lshr i64 %1, 32
  %d = trunc i64 %c to i16
  store i16 %b, ptr %0, align 1
  store i16 %d, ptr %p, align 1
  call void @use(i32 0)
  %q = getelementptr i8, ptr %0, i64 1
  %e = lshr i64 %1, 8
  %f = trunc i64 %e to i8
  %g = trunc i64 %1 to i8
  store i8 %f, ptr %0, align 1
  store i8 %g, ptr %q, align 1
  ret void
}

; Bytes that make up a number with the highest one first; a byte twice is none.
; CHECK-LABEL: @bytes
; CHECK:         [[V:%.*]] = load i32, ptr %0, align 1
; CHECK-NEXT:    [[S:%.*]] = call i32 @llvm.bswap.i32(i32 [[V]])
; CHECK-NEXT:    call void @use(i32 [[S]])
; CHECK-COUNT-2: load i8
define i32 @bytes(ptr %0) {
  %p1 = getelementptr i8, ptr %0, i64 1
  %p2 = getelementptr i8, ptr %0, i64 2
  %p3 = getelementptr i8, ptr %0, i64 3
  %a = load i8, ptr %0, align 1
  %b = load i8, ptr %p1, align 1
  %c = load i8, ptr %p2, align 1
  %d = load i8, ptr %p3, align 1
  %a1 = zext i8 %a to i32
  %a2 = shl i32 %a1, 24
  %b1 = zext i8 %b to i32
  %b2 = shl i32 %b1, 16
  %c1 = zext i8 %c to i32
  %c2 = shl i32 %c1, 8
  %d1 = zext i8 %d to i32
  %x = or i32 %a2, %b2
  %y = or i32 %c2, %d1
  %z = or i32 %x, %y
  call void @use(i32 %z)
  %e = load i8, ptr %0, align 1
  %f = load i8, ptr %0, align 1
  %e1 = zext i8 %e to i32
  %e2 = shl i32 %e1, 8
  %f1 = zext i8 %f to i32
  %g = or i32 %e2, %f1
  ret i32 %g
}
declare void @use(i32)

; A load from elsewhere may stand between them, but not one of what they write.
; CHECK-LABEL: @past
; CHECK:         [[A:%.*]] = load i32, ptr %1
; CHECK-NEXT:    store i64 8589934593, ptr [[P:%.*]], align 4
; CHECK-NEXT:    call void @escape
; CHECK-NEXT:    store i32 3, ptr [[P]], align 4
; CHECK-NEXT:    [[B:%.*]] = load i32, ptr [[P]], align 4
; CHECK-NEXT:    store i32 4, ptr
define i32 @past(i32 %0, ptr %1) {
  %p = alloca [2 x i32], align 4
  %q = getelementptr i32, ptr %p, i64 1
  store i32 1, ptr %p, align 4
  %a = load i32, ptr %1, align 4
  store i32 2, ptr %q, align 4
  call void @escape(ptr %p)
  store i32 3, ptr %p, align 4
  %b = load i32, ptr %p, align 4
  store i32 4, ptr %q, align 4
  call void @escape(ptr %p)
  %r = add i32 %a, %b
  ret i32 %r
}
declare void @escape(ptr)

; Debug records say what a variable is until the store of all of it.
; CHECK-LABEL: @variable
; CHECK:         [[A:%.*]] = add i32 %0, 1
; CHECK-NEXT:    #dbg_value(i32 1, !{{[0-9]+}}, !DIExpression(DW_OP_LLVM_fragment, 0, 32),
; CHECK-NEXT:    [[B:%.*]] = add i32 [[A]], 1
; CHECK-NEXT:    store i64 8589934593, ptr
; CHECK-NEXT:    call void @escape
define i32 @variable(i32 %0) !dbg !4 {
  %s = alloca [2 x i32], align 4
  %half = getelementptr i8, ptr %s, i64 4
    #dbg_declare(ptr %s, !6, !DIExpression(), !5)
  %a = add i32 %0, 1
  store i32 1, ptr %s, align 4
  %b = add i32 %a, 1
  store i32 2, ptr %half, align 4
  call void @escape(ptr %s)
  ret i32 %b
}

!llvm.module.flags = !{!0}
!llvm.dbg.cu = !{!1}
!0 = !{i32 2, !"Debug Info Version", i32 3}
!1 = distinct !DICompileUnit(language: DW_LANG_C11, file: !2, emissionKind: FullDebug)
!2 = !DIFile(filename: "a.c", directory: "/")
!3 = !DISubroutineType(types: !{null})
!4 = distinct !DISubprogram(name: "variable", file: !2, line: 1, type: !3, unit: !1, spFlags: DISPFlagDefinition)
!5 = !DILocation(line: 1, scope: !4)
!6 = !DILocalVariable(name: "s", scope: !4, file: !2, line: 1, type: !7)
!7 = !DIBasicType(name: "long", size: 64, encoding: DW_ATE_signed)
