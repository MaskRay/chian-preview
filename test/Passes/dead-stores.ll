; RUN: lamvil-bridge -verify -passes=dead-stores -emit=ll %s -o - | FileCheck %s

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

; An x86_fp80 has 10 bytes, an i72 has 9, and a <3 x float> has 12. The bytes behind them stay zero.
; CHECK-LABEL: @has_padding
; CHECK-COUNT-3: call void @llvm.memset
; CHECK-NOT:     memset
; CHECK:         ret void
define void @has_padding(ptr noalias %0, ptr noalias %1, ptr noalias %2, ptr noalias %3, x86_fp80 %x, i72 %y, <3 x float> %z) {
  call void @llvm.memset.p0.i64(ptr %0, i8 0, i64 16, i1 false)
  store x86_fp80 %x, ptr %0, align 16
  call void @llvm.memset.p0.i64(ptr %1, i8 0, i64 16, i1 false)
  store i72 %y, ptr %1, align 16
  call void @llvm.memset.p0.i64(ptr %2, i8 0, i64 16, i1 false)
  store <3 x float> %z, ptr %2, align 16
  call void @llvm.memset.p0.i64(ptr %3, i8 0, i64 10, i1 false)
  store x86_fp80 %x, ptr %3, align 16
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

declare void @llvm.memset.p0.i64(ptr, i8, i64, i1)
declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)

; memset() and memcpy() are stores, too.
; CHECK-LABEL: define void @filled(
; CHECK-NEXT:    call void @llvm.memset.p0.i64(ptr %0, i8 1, i64 24, i1 false)
; CHECK-NEXT:    ret void
define void @filled(ptr %0, ptr %1) {
  call void @llvm.memset.p0.i64(ptr %0, i8 0, i64 24, i1 0)
  call void @llvm.memcpy.p0.p0.i64(ptr %0, ptr %1, i64 16, i1 0)
  %3 = getelementptr i8, ptr %0, i64 16
  store i64 1, ptr %3
  call void @llvm.memset.p0.i64(ptr %0, i8 1, i64 24, i1 0)
  ret void
}

; Only the first 16 of 24 bytes are overwritten, the length is not known, and a volatile memset() stays.
; CHECK-LABEL: define void @filled_in_part(
; CHECK-COUNT-4: call void @llvm.memset
define void @filled_in_part(ptr %0, i64 %1) {
  call void @llvm.memset.p0.i64(ptr %0, i8 0, i64 8, i1 1)
  call void @llvm.memset.p0.i64(ptr %0, i8 0, i64 %1, i1 0)
  call void @llvm.memset.p0.i64(ptr %0, i8 0, i64 24, i1 0)
  call void @llvm.memset.p0.i64(ptr %0, i8 1, i64 16, i1 0)
  ret void
}

; memcpy() reads what the first store writes if %1 is %0 or points to it.
; CHECK-LABEL: define void @copied(
; CHECK:         store i64 1, ptr %0
; CHECK-NEXT:    call void @llvm.memcpy
define void @copied(ptr %0, ptr %1) {
  store i64 1, ptr %0
  call void @llvm.memcpy.p0.p0.i64(ptr %0, ptr %1, i64 8, i1 0)
  ret void
}

; CHECK-LABEL: define void @copied_from_elsewhere(
; CHECK-NEXT:    call void @llvm.memcpy
define void @copied_from_elsewhere(ptr noalias %0, ptr noalias %1) {
  store i64 1, ptr %0
  call void @llvm.memcpy.p0.p0.i64(ptr %0, ptr %1, i64 8, i1 0)
  ret void
}

; Debug records say what a variable is while a store is missing.
; CHECK-LABEL: @variables
; CHECK:         #dbg_value(i32 %1, ![[S:[0-9]+]], !DIExpression(DW_OP_LLVM_fragment, 0, 32),
; CHECK-NEXT:    [[X:%.*]] = add i32 %1, 1
; CHECK-NEXT:    store i32 [[X]]
; CHECK-NEXT:    #dbg_value(i32 7, ![[S]], !DIExpression(DW_OP_LLVM_fragment, 32, 32),
; CHECK-NEXT:    #dbg_value(i32 poison, ![[UNREAD:[0-9]+]], !DIExpression(),
; CHECK-NEXT:    br i1 %0
define void @variables(i1 %0, i32 %1) !dbg !7 {
  %s = alloca [2 x i32]
  %half = getelementptr i8, ptr %s, i64 4
  %unread = alloca i64
    #dbg_declare(ptr %s, !9, !DIExpression(), !8)
    #dbg_declare(ptr %unread, !10, !DIExpression(), !8)
  store i32 %1, ptr %s
  %x = add i32 %1, 1
  store i32 %x, ptr %s
  store i32 7, ptr %half
  call void @llvm.memset.p0.i64(ptr %unread, i8 0, i64 8, i1 false)
  br i1 %0, label %then, label %end
then:
  call void @keep(ptr %s)
  br label %end
end:
  ret void
}

!llvm.module.flags = !{!11}
!llvm.dbg.cu = !{!5}
!5 = distinct !DICompileUnit(language: DW_LANG_C11, file: !6, emissionKind: FullDebug)
!6 = !DIFile(filename: "a.c", directory: "/")
!7 = distinct !DISubprogram(name: "variables", file: !6, line: 1, type: !12, unit: !5, spFlags: DISPFlagDefinition)
!8 = !DILocation(line: 1, scope: !7)
!9 = !DILocalVariable(name: "s", scope: !7, file: !6, line: 1, type: !13)
!10 = !DILocalVariable(name: "unread", scope: !7, file: !6, line: 1, type: !13)
!11 = !{i32 2, !"Debug Info Version", i32 3}
!12 = !DISubroutineType(types: !{null})
!13 = !DIBasicType(name: "long", size: 64, encoding: DW_ATE_signed)
