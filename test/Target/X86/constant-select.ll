; A select of bools is 0 if both are false, whatever the condition is. Simplify folds it, unless a later pass leaves it.
; RUN: lamvil-bridge -O2 -encode -bisect-limit=0 -emit=obj %s -o %t.o && llvm-objdump -d --no-show-raw-insn --no-leading-addr %t.o | FileCheck %s
target datalayout = "e-m:e-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-f80:128-n8:16:32:64-S128"
target triple = "x86_64-unknown-linux-gnu"
; CHECK-LABEL: <both_false>:
; CHECK-NOT:     set
; CHECK:         retq
define zeroext i1 @both_false(i1 zeroext %c) {
  %s = select i1 %c, i1 false, i1 false
  ret i1 %s
}
; CHECK-LABEL: <inverted>:
; CHECK:         sete %al
define zeroext i1 @inverted(i1 zeroext %c) {
  %s = select i1 %c, i1 false, i1 true
  ret i1 %s
}
