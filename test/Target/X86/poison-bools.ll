; A trunc nuw of 6 to i1 is poison, but what depends on it must be 0 or 1 if it is frozen or not chosen.
; RUN: lamvil-bridge -O2 -emit=obj %s -o %t.o && llvm-objdump -d --no-show-raw-insn --no-leading-addr %t.o | FileCheck %s
target datalayout = "e-m:e-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-f80:128-n8:16:32:64-S128"
target triple = "x86_64-unknown-linux-gnu"
; CHECK-LABEL: <frozen>:
; CHECK:         andb $0x1
define i32 @frozen(i8 %x) {
  %t = trunc nuw i8 %x to i1
  %f = freeze i1 %t
  %z = zext i1 %f to i32
  ret i32 %z
}
; CHECK-LABEL: <nested>:
; CHECK:         andb $0x1, [[REG:%[a-z]+]]
; CHECK-NEXT:    orb [[REG]]
define i32 @nested(i1 %c, i1 %d, i8 %x) {
  %t = trunc nuw i8 %x to i1
  %i = select i1 %d, i1 true, i1 %t
  %s = select i1 %c, i1 true, i1 %i
  %z = zext i1 %s to i32
  ret i32 %z
}
