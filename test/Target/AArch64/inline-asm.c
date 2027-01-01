// REQUIRES: aarch64-objdump
// RUN: lamvil -fno-clang -verify -O0 --target=arm64-apple-macosx15 -c %s -o %t.O0.o && %aarch64-objdump -d --no-show-raw-insn %t.O0.o | FileCheck %s
// RUN: lamvil -fno-clang -verify -O2 --target=arm64-apple-macosx15 -c %s -o %t.O2.o && %aarch64-objdump -d --no-show-raw-insn %t.O2.o | FileCheck %s
// RUN: not lamvil -fno-clang --target=arm64-apple-macosx15 -c -DVECTOR %s -o %t.o 2>&1 | grep "inline asm: "
// RUN: not lamvil -fno-clang --target=arm64-apple-macosx15 -c -DSTATUS %s -o %t.o 2>&1 | grep "instruction 'stxr'"
#ifdef VECTOR
void vector(void) { __asm__("eor v0.16b, v1.16b, v2.16b"); }
#elif defined(STATUS)
void status(void) { __asm__("stxr w0, x0, [x1]"); }
#else
// CHECK-LABEL: <_encodings>:
// CHECK:      add x0, x1, #0xfff
// CHECK-NEXT: add w0, w1, w2, lsl #3
// CHECK-NEXT: add sp, sp, x1
// CHECK-NEXT: add x0, x1, w2, sxtw #2
// CHECK-NEXT: subs x0, x1, #0x1, lsl #12
// CHECK-NEXT: cmn w3, #0x1
// CHECK-NEXT: and x0, x1, #0xff00ff00ff00ff
// CHECK-NEXT: and w0, w1, #0xffffff00
// CHECK-NEXT: mvn x0, x1
// CHECK-NEXT: mov x0, #-0x2
// CHECK-NEXT: mov w0, #0x55555555
// CHECK-NEXT: mov x0, sp
// CHECK-NEXT: movk x0, #0x1, lsl #48
// CHECK-NEXT: madd x0, x1, x2, x3
// CHECK-NEXT: umull x0, w1, w2
// CHECK-NEXT: smulh x0, x1, x2
// CHECK-NEXT: udiv w0, w1, w2
// CHECK-NEXT: rev x0, x1
// CHECK-NEXT: clz w0, w1
// CHECK-NEXT: crc32cx w0, w1, x2
// CHECK-NEXT: lsl x0, x1, #3
// CHECK-NEXT: ror w0, w1, #0x5
// CHECK-NEXT: asr x0, x1, x2
// CHECK-NEXT: ubfx x0, x1, #4, #8
// CHECK-NEXT: bfi w0, w1, #4, #8
// CHECK-NEXT: sxtb x0, w1
// CHECK-NEXT: extr x0, x1, x2, #0x7
// CHECK-NEXT: csel x0, x1, x2, lo
// CHECK-NEXT: cset w0, hi
// CHECK-NEXT: ccmp x0, #0x3, #0x0, ne
// CHECK-NEXT: ldr x0, [x1, #0x8]
// CHECK-NEXT: ldr w0, [x1], #-0x4
// CHECK-NEXT: str q0, [x1, x2, lsl #4]
// CHECK-NEXT: ldrsb w0, [x1, w2, uxtw]
// CHECK-NEXT: ldur x0, [x1, #-0x8]
// CHECK-NEXT: strh w0, [x1, #0x2]!
// CHECK-NEXT: ldp x0, x1, [sp, #-0x10]!
// CHECK-NEXT: stp d0, d1, [x0, #0x10]
// CHECK-NEXT: prfm pldl1strm, [x0, #0x40]
// CHECK-NEXT: ldaxr w0, [x1]
// CHECK-NEXT: stlxrb w0, w1, [x2]
// CHECK-NEXT: ldxp x0, x1, [x2]
// CHECK-NEXT: ldar x0, [x1]
// CHECK-NEXT: casal x0, x1, [x2]
// CHECK-NEXT: swpa w0, w1, [x2]
// CHECK-NEXT: ldaddalh w0, w1, [x2]
// CHECK-NEXT: stset x0, [x1]
// CHECK-NEXT: fadd d0, d1, d2
// CHECK-NEXT: fmadd s0, s1, s2, s3
// CHECK-NEXT: fcmp d0, d1
// CHECK-NEXT: fcvtzs x0, d1
// CHECK-NEXT: ucvtf s0, w1
// CHECK-NEXT: fcvt s0, d1
// CHECK-NEXT: fmov x0, d1
// CHECK-NEXT: frinta d0, d1
// CHECK-NEXT: fcsel s0, s1, s2, gt
// CHECK-NEXT: dmb ishst
// CHECK-NEXT: dsb sy
// CHECK-NEXT: isb
// CHECK-NEXT: yield
// CHECK-NEXT: mrs x0, TPIDRRO_EL0
// CHECK-NEXT: msr FPCR, x0
// CHECK-NEXT: mrs x0, CNTVCT_EL0
// CHECK-NEXT: dc cvau, x0
// CHECK-NEXT: svc #0x80
// CHECK-NEXT: brk #0x1
void encodings(void) {
  __asm__ volatile("add x0, x1, #4095\n"
                   "add w0, w1, w2, lsl #3\n"
                   "add sp, sp, x1\n"
                   "add x0, x1, w2, sxtw #2\n"
                   "subs x0, x1, #1, lsl #12\n"
                   "cmp w3, #-1\n"
                   "and x0, x1, #0xff00ff00ff00ff\n"
                   "bic w0, w1, #255\n"
                   "mvn x0, x1\n"
                   "mov x0, #-2\n"
                   "mov w0, #0x55555555\n"
                   "mov x0, sp\n"
                   "movk x0, #1, lsl #48\n"
                   "madd x0, x1, x2, x3\n"
                   "umull x0, w1, w2\n"
                   "smulh x0, x1, x2\n"
                   "udiv w0, w1, w2\n"
                   "rev x0, x1\n"
                   "clz w0, w1\n"
                   "crc32cx w0, w1, x2\n"
                   "lsl x0, x1, #3\n"
                   "ror w0, w1, #5\n"
                   "asr x0, x1, x2\n"
                   "ubfx x0, x1, #4, #8\n"
                   "bfi w0, w1, #4, #8\n"
                   "sxtb x0, w1\n"
                   "extr x0, x1, x2, #7\n"
                   "csel x0, x1, x2, lo\n"
                   "cset w0, hi\n"
                   "ccmp x0, #3, #0, ne\n"
                   "ldr x0, [x1, #8]\n"
                   "ldr w0, [x1], #-4\n"
                   "str q0, [x1, x2, lsl #4]\n"
                   "ldrsb w0, [x1, w2, uxtw]\n"
                   "ldur x0, [x1, #-8]\n"
                   "strh w0, [x1, #2]!\n"
                   "ldp x0, x1, [sp, #-16]!\n"
                   "stp d0, d1, [x0, #16]\n"
                   "prfm pldl1strm, [x0, #64]\n"
                   "ldaxr w0, [x1]\n"
                   "stlxrb w0, w1, [x2]\n"
                   "ldxp x0, x1, [x2]\n"
                   "ldar x0, [x1]\n"
                   "casal x0, x1, [x2]\n"
                   "swpa w0, w1, [x2]\n"
                   "ldaddalh w0, w1, [x2]\n"
                   "stset x0, [x1]\n"
                   "fadd d0, d1, d2\n"
                   "fmadd s0, s1, s2, s3\n"
                   "fcmp d0, d1\n"
                   "fcvtzs x0, d1\n"
                   "ucvtf s0, w1\n"
                   "fcvt s0, d1\n"
                   "fmov x0, d1\n"
                   "frinta d0, d1\n"
                   "fcsel s0, s1, s2, gt\n"
                   "dmb ishst\n"
                   "dsb sy\n"
                   "isb\n"
                   "yield\n"
                   "mrs x0, TPIDRRO_EL0\n"
                   "msr FPCR, x0\n"
                   "mrs x0, CNTVCT_EL0\n"
                   "dc cvau, x0\n"
                   "svc #0x80\n"
                   "brk #1\n");
}
// CHECK-LABEL: <_labels>:
// CHECK:      tbz x[[#X:]], #0x3f, 0x[[#%x,END:]]
// CHECK:      cbz x[[#X]], 0x[[#END]]
// CHECK:      b.ne
// CHECK:      [[#END]]:
long labels(long x) {
  __asm__("1: tbz %0, #63, 2f // A comment.\n\tcbz %0, 2f ; another one\n\tsubs %0, %0, #1\n\tb.ne 1b\n2:" : "+r"(x) : : "cc");
  return x;
}
// An array in memory, a zero register, a constant, a register that a function must not change and the link register.
// CHECK-LABEL: <_operands>:
// CHECK:      {{stp d9,|stur}} d8, [
// CHECK:      ldr x[[#R:]], [x[[#]]]
// CHECK-NEXT: add x[[#R]], xzr, x[[#R]]
// CHECK-NEXT: add x[[#R]], x[[#R]], #0xfff
// CHECK-NEXT: fmov d8, x[[#R]]
// CHECK-NEXT: mov x30, x[[#R]]
// CHECK:      {{ldp d9,|ldur}} d8, [
// CHECK:      ret
long operands(char *p) {
  long r;
  __asm__("ldr %0, %1\n add %0, %x2, %0\n add %0, %0, %x3\n fmov d8, %0\n mov x30, %0"
          : "=&r"(r) : "Q"(*(char (*)[8])p), "rZ"(0L), "I"(4095) : "d8", "lr");
  return r;
}
// Arithmetic stays between the changes of the rounding mode.
// CHECK-LABEL: <_rounded>:
// CHECK:      msr FPCR,
// CHECK:      fdiv
// CHECK:      msr FPCR,
double rounded(double a, double b) {
  __asm__ volatile("msr fpcr, %0" : : "r"(0x400000l));
  const double result = a / b;
  __asm__ volatile("msr fpcr, %0" : : "r"(0l));
  return result;
}
// CHECK-LABEL: <_jump>:
// CHECK:      cbz w{{[0-9]+}}, 0x[[AT_ZERO:[0-9a-f]+]]
// CHECK-NEXT: mov w[[NUMBER:[0-9]+]], #0x0
// CHECK-NEXT: b 0x[[AT_END:[0-9a-f]+]]
// CHECK-NEXT: [[AT_ZERO]]: {{ *}}mov w[[NUMBER]], #0x1
// CHECK-NEXT: [[AT_END]]:
int jump(int x) {
  asm goto("cbz %w0, %l[zero]" : : "r"(x) : : zero);
  return x;
zero:
  return 7;
}
#endif
