; The code generators call memcpy by its name, which is no symbol of the module. A variable that no function uses does
; not get in its way.
; RUN: lamvil-bridge -O0 -emit=obj %s -o %t.o && llvm-objdump -r %t.o | FileCheck %s
; RUN: lamvil-bridge -O2 -emit=obj %s -o %t.o && llvm-objdump -r %t.o | FileCheck %s
; CHECK:     R_X86_64_PLT32 memcpy
; CHECK-NOT: unused
target datalayout = "e-m:e-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-f80:128-n8:16:32:64-S128"
target triple = "x86_64-unknown-linux-gnu"

@unused = external global i32
declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)

define void @copy(ptr %0, ptr %1, i64 %2) {
  call void @llvm.memcpy.p0.p0.i64(ptr %0, ptr %1, i64 %2, i1 false)
  ret void
}
