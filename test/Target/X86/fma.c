// Products and sums with one rounding: what the result overwrites, signs, and factors or sums in memory.
// RUN: lamvil -fno-clang -verify -O2 -mfma -S %s -o %t.s && FileCheck %s --implicit-check-not=.byte < %t.s
// RUN: lamvil -fno-clang -O2 -mfma -c %s -o %t.1.o && clang -c %t.s -o %t.2.o
// RUN: llvm-objdump -d --no-addresses %t.1.o | grep -v nop | tail -n +3 > %t.expected && llvm-objdump -d --no-addresses %t.2.o | grep -v nop | tail -n +3 | diff %t.expected -
// RUN: lamvil -fno-clang -O0 -mfma -S %s -o - | FileCheck %s --check-prefix=O0
// RUN: lamvil -fno-clang -O2 -mfma -ffp-contract=off -S %s -o - | FileCheck %s --check-prefix=OFF
// RUN: lamvil -fno-clang -O2 -mavx -S %s -o - | FileCheck %s --check-prefix=AVX
// RUN: lamvil -mfma -dM -E -xc %s | grep -cE '__(AVX|FMA|SSE4_2)__ 1' | FileCheck %s --check-prefix=MACROS

// MACROS: 3
typedef float Floats __attribute__((vector_size(16)));
typedef double Doubles __attribute__((vector_size(64)));

// CHECK-LABEL: add:
// CHECK:       vfmadd213sd xmm0, xmm1, xmm2
// O0-LABEL:    add:
// O0:          vfmadd213sd
// OFF-LABEL:   add:
// OFF:         vmulsd xmm0, xmm0, xmm1
// OFF-NEXT:    vaddsd xmm0, xmm0, xmm2
double add(double x, double y, double z) { return x * y + z; }

// CHECK-LABEL: subtract:
// CHECK:       vfmsub213ss xmm0, xmm1, xmm2
float subtract(float x, float y, float z) { return x * y - z; }

// CHECK-LABEL: negate_product:
// CHECK:       vfnmadd213sd xmm0, xmm1, xmm2
double negate_product(double x, double y, double z) { return z - x * y; }

// CHECK-LABEL: negate_both:
// CHECK:       vfnmsub213sd xmm0, xmm1, xmm2
double negate_both(double x, double y, double z) { return -(x * y) - z; }

// CHECK-LABEL: load_sum:
// CHECK:       vfmadd213sd xmm0, xmm1, qword ptr [rdi]
// CHECK-LABEL: load_factor:
// CHECK:       vfmadd132sd xmm0, xmm1, qword ptr [rdi]
double load_sum(double x, double y, double *z) { return x * y + *z; }
double load_factor(double y, double z, double *x) { return *x * y + z; }

// The sum is that of the next iteration.
// CHECK-LABEL: dot:
// CHECK:       vfmadd231ss xmm0, xmm{{[0-9]+}}, dword ptr [
float dot(float *x, float *y, int n) {
  float sum = 0;
  for (int i = 0; i < n; i++)
    sum += x[i] * y[i];
  return sum;
}

// The factor is that of the next iteration.
// CHECK-LABEL: horner:
// CHECK:       vfmadd213sd xmm0, xmm1, qword ptr [
double horner(double *c, double x, int n) {
  double sum = 0;
  for (int i = 0; i < n; i++)
    sum = sum * x + c[i];
  return sum;
}

// The constant is a factor and the sum.
// CHECK-LABEL: constant:
// CHECK:       vfmadd{{[0-9]+}}sd
double constant(double x) { return x * 0.1 + 0.1; }

// CHECK-LABEL: vector:
// CHECK:       vfmadd213ps xmm0, xmm1, xmm2
// CHECK-LABEL: vectors:
// CHECK-COUNT-4: vfnmadd{{[0-9]+}}pd {{.*}}xmmword ptr [
Floats vector(Floats x, Floats y, Floats z) { return x * y + z; }
void vectors(Doubles *restrict r, Doubles *x, Doubles *y) { *r = *r - *x * *y; }

// In the loop on vectors, too.
// CHECK-LABEL: scale:
// CHECK-NOT:   vmul
// CHECK:       vfmadd{{[0-9]+}}ps xmm{{[0-9]+}}, xmm{{[0-9]+}}, xmmword ptr [
// CHECK:       vfmadd{{[0-9]+}}ss
// OFF-LABEL:   scale:
// OFF-NOT:     vfmadd
// OFF:         ret
void scale(float *restrict y, float *restrict x, float a, int n) {
  for (int i = 0; i < n; i++)
    y[i] += a * x[i];
}

// CHECK-LABEL: function:
// CHECK:       vfmadd213sd xmm0, xmm1, xmm2
// O0-LABEL:    function:
// O0:          vfmadd213sd
// OFF-LABEL:   function:
// OFF:         vfmadd213sd xmm0, xmm1, xmm2
// AVX-LABEL:   function:
// AVX:         jmp "fma"@PLT
double function(double x, double y, double z) { return __builtin_fma(x, y, z); }

// CHECK-LABEL: extended:
// CHECK:       fmulp
long double extended(long double x, long double y, long double z) { return x * y + z; }

// Also the vectors of one call.
// CHECK-LABEL: elementwise:
// CHECK:       vfnmadd213ps xmm0, xmm1, xmm2
// AVX-LABEL:   elementwise:
// AVX-COUNT-4: call "fmaf"@PLT
Floats elementwise(Floats x, Floats y, Floats z) { return __builtin_elementwise_fma(x, -y, z); }
