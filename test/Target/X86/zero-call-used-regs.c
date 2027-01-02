// -fzero-call-used-regs=: a return clears the registers that the function used, but not those of the result or those
// that it has to preserve.
// RUN: lamvil -fno-clang -verify -O2 -fzero-call-used-regs=used -S %s -o - | FileCheck %s --check-prefixes=CHECK,USED
// RUN: lamvil -fno-clang -verify -O2 -fzero-call-used-regs=used-gpr -S %s -o - | FileCheck %s --check-prefixes=CHECK,GENERAL
// RUN: lamvil -fno-clang -O2 -fzero-call-used-regs=used -fzero-call-used-regs=skip -S %s -o - | FileCheck %s --check-prefix=SKIP
// RUN: lamvil -fno-clang -fzero-call-used-regs=used -S %s -o - | FileCheck %s --check-prefix=O0
// RUN: not lamvil -fno-clang -O2 -fzero-call-used-regs=used -DMS -c %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=MS
// SKIP-NOT: xor
#ifdef MS
// MS: -fzero-call-used-regs= with other calling conventions is not supported yet
__attribute__((ms_abi)) int ms(int x) { return x; }
#endif

// CHECK-LABEL: product:
// CHECK-NOT:   xor eax
// CHECK:       xor esi, esi
// CHECK-NEXT:  xor edi, edi
// CHECK-NEXT:  ret
// O0-LABEL:    product:
// O0:          pop rbp
// O0:          xor ecx, ecx
// O0:          xor r11d, r11d
// O0-NEXT:     xorps xmm0, xmm0
// O0:          xorps xmm15, xmm15
// O0-NEXT:     ret
int product(int a, int b) { return a * b + 3; }

// CHECK-LABEL:  scaled:
// CHECK:        xor edi, edi
// USED-NEXT:    xorps xmm1, xmm1
// GENERAL-NOT:  xorps
// CHECK:        ret
double scaled(double x, double y, int *p) {
  *p = 3;
  return x * y;
}

// Two registers have the result.
struct Pair { long first, second; };
// CHECK-LABEL: pair:
// CHECK-NOT:   xor e{{[ad]}}x
// CHECK:       xor edi, edi
// CHECK-NEXT:  ret
struct Pair pair(long x) { return (struct Pair){x, 1}; }

// A tail call clears nothing. Registers that the callee may change are not used.
void callee(void);
// CHECK-LABEL: tail:
// CHECK:       jmp "callee"
// CHECK-LABEL: kept:
// CHECK:       pop rbx
// CHECK:       xor edi, edi
// CHECK-NEXT:  ret
void tail(void) { callee(); }
int kept(int x) { return callee(), x; }

// An alternative to the addition of 8 to rsp loads rcx.
// CHECK-LABEL: aligns_stack:
// CHECK:       pop rcx
// CHECK:       xor ecx, ecx
int aligns_stack(void) { return callee(), 5; }

// CHECK-LABEL: clobbers:
// CHECK:       xor r9d, r9d
// CHECK-NEXT:  ret
void clobbers(void) { __asm__("" : : : "r9", "r12"); }
