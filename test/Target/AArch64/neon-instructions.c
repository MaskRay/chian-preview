// The builtins of arm_neon.h that are single instructions: each shape of operands.
// REQUIRES: aarch64-objdump
// RUN: lamvil -fno-clang -verify -stats -O2 --target=arm64-apple-macosx15 -c %s -o %t.o 2>&1 | FileCheck %s --check-prefix=STATS --allow-empty
// RUN: %aarch64-objdump --macho -d --mattr=+all --no-show-raw-insn --no-print-imm-hex %t.o | FileCheck %s --check-prefixes=CHECK,O2
// RUN: lamvil -fno-clang -verify -O0 --target=arm64-apple-macosx15 -c %s -o %t.O0.o
// RUN: %aarch64-objdump --macho -d --mattr=+all --no-show-raw-insn --no-print-imm-hex %t.O0.o | FileCheck %s
// RUN: not lamvil -fno-clang -O2 --target=arm64-apple-macosx15 -emit-llvm %s -o - 2>&1 | FileCheck %s --check-prefix=IR
// STATS-NOT: select:
// STATS-NOT: encode:
// IR: error: LLVM IR for the instructions behind arm_neon.h is not supported
typedef __attribute__((neon_vector_type(8))) signed char int8x8_t;
typedef __attribute__((neon_vector_type(16))) signed char int8x16_t;
typedef __attribute__((neon_vector_type(4))) unsigned uint32x4_t;
typedef __attribute__((neon_vector_type(2))) float float32x2_t;
typedef __attribute__((neon_vector_type(4))) float float32x4_t;
// CHECK-LABEL: _one_source:
// CHECK:       cnt.16b v{{[0-9]+}}, v{{[0-9]+}}
int8x16_t one_source(int8x16_t a) { return __builtin_neon_vcntq_v(a, 32); }
// CHECK-LABEL: _two_sources:
// CHECK:       uhadd.4h v{{[0-9]+}}, v{{[0-9]+}}, v{{[0-9]+}}
int8x8_t two_sources(int8x8_t a, int8x8_t b) { return __builtin_neon_vhadd_v(a, b, 17); }
// O2-LABEL: _tied:
// O2-NEXT:  sadalp.4s v0, v1
// O2-NEXT:  ret
int8x16_t tied(int8x16_t a, int8x16_t b) { return __builtin_neon_vpadalq_v(a, b, 34); }
// O2-LABEL: _tied2:
// O2-NEXT:  fmla.4s v0, v1, v2
// O2-NEXT:  ret
int8x16_t tied2(int8x16_t a, int8x16_t b, int8x16_t c) { return __builtin_neon_vfmaq_v(a, b, c, 41); }
// CHECK-LABEL: _narrow:
// CHECK:       sqxtun.4h v{{[0-9]+}}, v{{[0-9]+}}
int8x8_t narrow(int8x16_t a) { return __builtin_neon_vqmovun_v(a, 17); }
// CHECK-LABEL: _widen:
// CHECK:       sqdmull.2d v{{[0-9]+}}, v{{[0-9]+}}, v{{[0-9]+}}
int8x16_t widen(int8x8_t a, int8x8_t b) { return __builtin_neon_vqdmull_v(a, b, 35); }
// CHECK-LABEL: _shift:
// CHECK:       srshr.2d v{{[0-9]+}}, v{{[0-9]+}}, #64
int8x16_t shift(int8x16_t a) { return __builtin_neon_vrshrq_n_v(a, 64, 35); }
// CHECK-LABEL: _shift_scalar:
// CHECK:       sqrshrun b{{[0-9]+}}, h{{[0-9]+}}, #3
unsigned char shift_scalar(short a) { return __builtin_neon_vqrshrunh_n_s16(a, 3); }
// A vector of one element takes the scalar instruction.
// CHECK-LABEL: _one_element:
// CHECK:       uqsub d{{[0-9]+}}, d{{[0-9]+}}, d{{[0-9]+}}
int8x8_t one_element(int8x8_t a, int8x8_t b) { return __builtin_neon_vqsub_v(a, b, 19); }
// FSQRT has no such form in this encoding.
// CHECK-LABEL: _root:
// CHECK:       fsqrt.2d v{{[0-9]+}}, v{{[0-9]+}}
int8x8_t root(int8x8_t a) { return __builtin_neon_vsqrt_v(a, 10); }
// Bit 29 says that integers have no sign; that of FMAX makes it FMAXP.
// CHECK-LABEL: _largest:
// CHECK:       fmax.2s v{{[0-9]+}}, v{{[0-9]+}}, v{{[0-9]+}}
int8x8_t largest(int8x8_t a, int8x8_t b) { return __builtin_neon_vmax_v(a, b, 9); }
// CHECK-LABEL: _round_down:
// CHECK:       fcvtmu.4s v{{[0-9]+}}, v{{[0-9]+}}
int8x16_t round_down(int8x16_t a) { return __builtin_neon_vcvtmq_u32_v(a, 50); }
// CHECK-LABEL: _fixed_point:
// CHECK:       ucvtf.2s v{{[0-9]+}}, v{{[0-9]+}}, #5
int8x8_t fixed_point(int8x8_t a) { return __builtin_neon_vcvt_n_f32_v(a, 5, 18); }
// CHECK-LABEL: _sum:
// CHECK:       faddp.4s v{{[0-9]+}}, v{{[0-9]+}}, v{{[0-9]+}}
// CHECK:       faddp.2s s{{[0-9]+}}, v{{[0-9]+}}
float sum(float32x4_t a) { return __builtin_neon_vaddvq_f32(a); }
// CHECK-LABEL: _by_lane:
// CHECK:       sqrdmulh.8h v{{[0-9]+}}, v{{[0-9]+}}, v{{[0-9]+}}
int8x16_t by_lane(int8x16_t a, int8x8_t b) { return __builtin_neon_vqrdmulhq_lane_v(a, b, 3, 33); }
// Words with bit 31 set.
// CHECK-LABEL: _sha3:
// CHECK:       xar.2d v{{[0-9]+}}, v{{[0-9]+}}, v{{[0-9]+}}, #63
// CHECK:       sha512h.2d q{{[0-9]+}}, q{{[0-9]+}}, v{{[0-9]+}}
int8x16_t sha3(int8x16_t a, int8x16_t b) {
  return __builtin_neon_vsha512hq_u64(a, __builtin_neon_vxarq_u64(a, b, 63, 51), b, 51);
}
// A scalar between vectors.
// CHECK-LABEL: _sha1:
// CHECK:       sha1h s{{[0-9]+}}, s{{[0-9]+}}
// CHECK:       sha1c.4s q{{[0-9]+}}, s{{[0-9]+}}, v{{[0-9]+}}
int8x16_t sha1(uint32x4_t a, unsigned b, uint32x4_t c) {
  return (int8x16_t)__builtin_neon_vsha1cq_u32(a, __builtin_neon_vsha1h_u32(b), c);
}
// CHECK-LABEL: _dot:
// CHECK:       udot.2s v{{[0-9]+}}, v{{[0-9]+}}, v{{[0-9]+}}
int8x8_t dot(int8x8_t s, int8x8_t a, int8x8_t b) { return __builtin_neon_vdot_u32(s, a, b, 18); }
// CHECK-LABEL: _rotated:
// CHECK:       fcmla.2d v{{[0-9]+}}, v{{[0-9]+}}, v{{[0-9]+}}, #180
// CHECK:       fcadd.4s v{{[0-9]+}}, v{{[0-9]+}}, v{{[0-9]+}}, #270
int8x16_t rotated(int8x16_t s, int8x16_t a, int8x16_t b) {
  return __builtin_neon_vcaddq_rot270_f32(__builtin_neon_vcmlaq_rot180_f64(s, a, b, 42), a, 41);
}
// CHECK-LABEL: _product:
// CHECK:       pmull.1q v{{[0-9]+}}, v{{[0-9]+}}, v{{[0-9]+}}
unsigned __int128 product(unsigned long a, unsigned long b) { return __builtin_neon_vmull_p64(a, b); }

// The flag of saturating instructions is read after them, also if their result is used later.
// O2-LABEL: _saturates:
// O2:       uqadd.16b
// O2:       bl _flag
int flag(void);
int8x16_t saturates(int8x16_t a, int8x16_t b, int *p) {
  int8x16_t r = __builtin_neon_vqaddq_v(a, b, 48);
  *p = flag();
  return r;
}

// Registers of a table or a structure are consecutive.
typedef struct { int8x16_t val[2]; } Two;
typedef struct { int8x16_t val[3]; } Three;
// O2-LABEL: _load2:
// O2:       ldp q0, q1, [x2]
// O2-NEXT:  uzp1.4s
// O2-NEXT:  uzp2.4s
void load2(Two *r, const int **p) { __builtin_neon_vld2q_v(r, (*p)++, 50); }
// CHECK-LABEL: _load3:
// CHECK:       ld3.4s { v16, v17, v18 }, [x{{[0-9]+}}]
// O2-NOT:   ld3
// O2:       ret
void load3(Three *r, const int *p) { __builtin_neon_vld3q_v(r, p, 50); }
// The store between them makes two instructions of these.
// O2-LABEL: _load3_twice:
// O2:       ld3.16b { v16, v17, v18 }, [x1]
// O2:       str w2, [x1]
// O2:       ld3.16b { v16, v17, v18 }, [x1]
void load3_twice(Three *r, int *p, int x) {
  __builtin_neon_vld3q_v(r, p, 48);
  *p = x;
  __builtin_neon_vld3q_v(r + 1, p, 48);
}
// CHECK-LABEL: _store4:
// CHECK:       st4.4h { v16, v17, v18, v19 }, [x{{[0-9]+}}]
void store4(short *p, int8x8_t a, int8x8_t b) { __builtin_neon_vst4_v(p, a, b, b, a, 17); }
// O2-LABEL: _store_lane:
// O2:       str {{[sw][0-9]+}}, [x0]
// O2:       str {{[sw][0-9]+}}, [x0, #4]
void store_lane(int *p, int8x16_t a, int8x16_t b) { __builtin_neon_vst2q_lane_v(p, a, b, 1, 50); }
// CHECK-LABEL: _table:
// CHECK:       tbl.16b v{{[0-9]+}}, { v16, v17 }, v{{[0-9]+}}
int8x16_t table(int8x16_t a, int8x16_t b, int8x16_t i) { return __builtin_neon_vqtbl2q_v(a, b, i, 48); }
// CHECK-LABEL: _table_or:
// CHECK:       tbx.16b v{{[0-9]+}}, { v16, v17, v18 }, v{{[0-9]+}}
int8x16_t table_or(int8x16_t r, int8x16_t a, int8x16_t b, int8x16_t i) {
  return __builtin_neon_vqtbx3q_v(r, a, b, a, i, 48);
}
// Three vectors of 64 bits are not a whole number of registers: indices from 24 on give elements of r.
// CHECK-LABEL: _table_of_halves:
// CHECK:       tbl.8b v{{[0-9]+}}, { v16, v17 }, v{{[0-9]+}}
// O2:       cmhi.8b
// CHECK:       bsl.8b
int8x8_t table_of_halves(int8x8_t r, int8x8_t a, int8x8_t b, int8x8_t i) {
  return __builtin_neon_vtbx3_v(r, a, b, a, i, 16);
}
