; llvm.expect becomes the weights of the branches that it decides.
; RUN: llvm-as %s -o %t.bc && lamvil-bridge -O2 -passes=lower-expect,simplifycfg,instcombine %t.bc -emit=ll -o - | FileCheck %s

declare i64 @llvm.expect.i64(i64, i64)
declare void @f()

; CHECK-LABEL: @likely(
; CHECK-NEXT:    %1 = icmp eq i32 %x, 0
; CHECK-NEXT:    br i1 %1, label %3, label %2, !prof [[LIKELY:![0-9]+]]
define i32 @likely(i32 %x) {
  %c = icmp eq i32 %x, 0
  %z = zext i1 %c to i64
  %e = call i64 @llvm.expect.i64(i64 %z, i64 1)
  %b = icmp ne i64 %e, 0
  br i1 %b, label %end, label %call
call:
  call void @f()
  br label %end
end:
  ret i32 %x
}

; Inverted, and a predicted branch does not become a select.
; CHECK-LABEL: @inverted(
; CHECK-NEXT:    br i1 %c, label %2, label %1, !prof [[LIKELY]]
define i32 @inverted(i1 %c) {
  %z = zext i1 %c to i64
  %e = call i64 @llvm.expect.i64(i64 %z, i64 1)
  %b = icmp eq i64 %e, 0
  br i1 %b, label %rare, label %end
rare:
  br label %end
end:
  %r = phi i32 [ 1, %0 ], [ 2, %rare ]
  ret i32 %r
}

; Both tests of a && b.
; CHECK-LABEL: @both(
; CHECK:         br i1 {{.*}}, !prof [[LIKELY]]
; CHECK:         br i1 {{.*}}, !prof [[LIKELY]]
define void @both(i32 %x, ptr %p) {
  %a = icmp sgt i32 %x, 0
  br i1 %a, label %rhs, label %join
rhs:
  %y = load volatile i32, ptr %p
  %c = icmp sgt i32 %y, 7
  br label %join
join:
  %and = phi i1 [ false, %0 ], [ %c, %rhs ]
  %z = zext i1 %and to i64
  %e = call i64 @llvm.expect.i64(i64 %z, i64 1)
  %b = icmp ne i64 %e, 0
  br i1 %b, label %call, label %end
call:
  call void @f()
  br label %end
end:
  ret void
}
; CHECK: [[LIKELY]] = !{!"branch_weights", i32 1048575, i32 1}
