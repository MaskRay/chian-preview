; Unsupported functions pass through; unreachable blocks and the phi entries for
; them disappear; phis whose entries are in another order keep their values.
; RUN: llvm-as %s -o %t.bc && lamvil-bridge -verify -report-stats -bisect-limit=0 -emit=ll %t.bc -o - 2> %t.err | FileCheck %s
; RUN: FileCheck --check-prefix=REPORT %s < %t.err

; REPORT:      {{.*}}	stats	passes: address of a block	1
; REPORT-NEXT: {{.*}}	stats	passes: operand bundle	1

declare void @g()

; CHECK-LABEL: @bundle
; CHECK: call void @g() [ "deopt"() ]
define void @bundle() {
  call void @g() [ "deopt"() ]
  ret void
}

; An assumption may be dropped.
; CHECK-LABEL: @assume
; CHECK-NEXT: ret void
define void @assume(ptr %p) {
  call void @llvm.assume(i1 true) [ "align"(ptr %p, i64 8) ]
  ret void
}

; CHECK-LABEL: @blockaddress
; CHECK: store ptr blockaddress(@blockaddress, %a), ptr %p
define void @blockaddress(ptr %p) {
  store ptr blockaddress(@blockaddress, %a), ptr %p
  br label %a
a:
  ret void
}

; CHECK-LABEL: @phis
; CHECK:      phi i32 [ 1, %2 ], [ 2, %1 ]
; CHECK-NEXT: phi i32 [ 3, %2 ], [ 4, %1 ]
; CHECK-NOT:  add
define i32 @phis(i1 %0) {
  br i1 %0, label %a, label %b
a:
  br label %b
dead:
  %d = add i32 %d, 1
  br label %b
b:
  %x = phi i32 [ 1, %a ], [ %d, %dead ], [ 2, %1 ]
  %y = phi i32 [ 4, %1 ], [ 3, %a ], [ %d, %dead ]
  %z = mul i32 %x, %y
  ret i32 %z
}
