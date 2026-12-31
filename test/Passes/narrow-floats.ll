; RUN: llvm-as %s -o %t.bc && lamvil-bridge -verify -passes=narrow-floats -emit=ll %t.bc -o - | FileCheck %s

; Float is enough if the operands are floats and the result is rounded to float.
; CHECK-LABEL: @narrow_float
; CHECK:       [[M:%.*]] = fmul float %0, 3.000000e+00
; CHECK-NEXT:  [[S:%.*]] = call float @llvm.sqrt.f32(float %1)
; CHECK-NEXT:  [[A:%.*]] = call float @llvm.fabs.f32(float %0)
; CHECK-NEXT:  [[N:%.*]] = fneg float [[A]]
; CHECK-NEXT:  fcmp olt float [[N]], %1
; CHECK:       fmul double {{%.*}}, 1.000000e-01
; CHECK:       fcmp olt double {{%.*}}, 1.000000e-01
; The flag ninf of a double does not hold for a float.
; CHECK:       fmul nnan float %0, %0
declare double @llvm.fabs.f64(double)
declare double @llvm.sqrt.f64(double)
define float @narrow_float(float %0, float %1, ptr %2) {
  %x = fpext float %0 to double
  %y = fpext float %1 to double
  %a = fmul double %x, 3.0
  %a1 = fptrunc double %a to float
  %b = call double @llvm.sqrt.f64(double %y)
  %b1 = fptrunc double %b to float
  %c = call double @llvm.fabs.f64(double %x)
  %d = fneg double %c
  %e = fcmp olt double %d, %y
  store i1 %e, ptr %2
  ; Float has no 0.1.
  %g = fmul double %x, 1.000000e-01
  %h = fptrunc double %g to float
  store float %h, ptr %2
  %i = fcmp olt double %x, 1.000000e-01
  store i1 %i, ptr %2
  %j = fmul nnan ninf double %x, %x
  %k = fptrunc nnan double %j to float
  store float %k, ptr %2
  %r = fsub float %a1, %b1
  ret float %r
}


; The 64 digits of x87 are more than twice those of float, but not of double. floor is exact.
; CHECK-LABEL: @long_double
; CHECK:       fadd float %0, %1
; CHECK:       call double @llvm.floor.f64(double %2)
; CHECK:       fadd x86_fp80
; CHECK:       call x86_fp80 @llvm.sqrt.f80(
; CHECK:       ret void
declare x86_fp80 @llvm.floor.f80(x86_fp80)
declare x86_fp80 @llvm.sqrt.f80(x86_fp80)
define void @long_double(float %0, float %1, double %2, double %3, ptr %4) {
  %a = fpext float %0 to x86_fp80
  %b = fpext float %1 to x86_fp80
  %c = fpext double %2 to x86_fp80
  %d = fpext double %3 to x86_fp80
  %e = fadd x86_fp80 %a, %b
  %e1 = fptrunc x86_fp80 %e to float
  store volatile float %e1, ptr %4
  %f = call x86_fp80 @llvm.floor.f80(x86_fp80 %c)
  %f1 = fptrunc x86_fp80 %f to double
  store volatile double %f1, ptr %4
  %g = fadd x86_fp80 %c, %d
  %g1 = fptrunc x86_fp80 %g to double
  store volatile double %g1, ptr %4
  %h = call x86_fp80 @llvm.sqrt.f80(x86_fp80 %c)
  %h1 = fptrunc x86_fp80 %h to double
  store volatile double %h1, ptr %4
  ret void
}

; Extensions of two types.
; CHECK-LABEL: @mixed
; CHECK:       fsub x86_fp80
; CHECK:       call x86_fp80 @llvm.floor.f80(
; CHECK:       fcmp olt x86_fp80
define i1 @mixed(float %0, double %1, ptr %2) {
  %a = fpext float %0 to x86_fp80
  %b = fpext double %1 to x86_fp80
  %c = fsub x86_fp80 %a, %b
  %d = fptrunc x86_fp80 %c to float
  store volatile float %d, ptr %2
  %e = call x86_fp80 @llvm.floor.f80(x86_fp80 %b)
  %f = fptrunc x86_fp80 %e to float
  store volatile float %f, ptr %2
  %g = fcmp olt x86_fp80 %a, %b
  ret i1 %g
}
