; %arbitrary is undefined on each path that runs, so no path stores it to the
; slot from which %unwind reloads it after the call. The check accepts that.
; RUN: llvm-as %s -o %t.bc && lamvil-bridge -verify -passes=licm %t.bc -o %t.o

target datalayout = "e-m:e-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-f80:128-n8:16:32:64-S128"
target triple = "x86_64-unknown-linux-gnu"

declare void @f(i32)
declare i32 @__gxx_personality_v0(...)

define i32 @g() personality ptr @__gxx_personality_v0 {
  invoke void @f(i32 0)
          to label %next unwind label %pad
next:
  invoke void @f(i32 0)
          to label %last unwind label %pad
last:
  invoke void @f(i32 0)
          to label %exit unwind label %pad2
exit:
  ret i32 0
unreachable:
  %lp = landingpad { ptr, i32 }
          cleanup
  invoke void @f(i32 0)
          to label %exit unwind label %pad
pad:
  %arbitrary = phi i32 [ 0, %unreachable ], [ undef, %next ], [ undef, %0 ]
  %lp1 = landingpad { ptr, i32 }
          cleanup
  br label %unwind
pad2:
  %lp2 = landingpad { ptr, i32 }
          cleanup
  br label %unwind
unwind:
  %p = phi i32 [ %arbitrary, %pad ], [ 0, %pad2 ]
  call void @f(i32 %p)
  ret i32 0
}
