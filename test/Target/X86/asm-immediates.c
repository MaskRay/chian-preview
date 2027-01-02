// A constant is an immediate also if only inlining shows it, as long as the constraint allows its value.
// RUN: lamvil -fno-clang -O0 -c %s -o %t.O0.o
// RUN: lamvil -fno-clang -O2 -c %s -o %t.o && llvm-objdump -dr --no-show-raw-insn --no-addresses %t.o | FileCheck %s
#define INLINE static inline __attribute__((always_inline))
INLINE void add(long v, long *p) { asm volatile("addq %1, %0" : "+m"(*p) : "er"(v)); }
INLINE void and(int v, unsigned char *p) { asm volatile("andb %b1, %0" : "+m"(*p) : "iq"(v)); }
INLINE void or(unsigned char v, unsigned char *p) { asm volatile("orb %1, %0" : "+m"(*p) : "iq"(v)); }
INLINE void shift(unsigned v, int *p) { asm volatile("shll %b1, %0" : "+m"(*p) : "Ic"(v)); }
INLINE void plain(int v, int *p) { asm volatile("addl %1, %0" : "+m"(*p) : "r"(v)); }
INLINE void move(unsigned long v) { asm volatile("movl %1, %%r8d; lfence" :: "r"(0), "g"(v) : "r8"); }
INLINE int in_out(int v, int *p) { asm volatile("addl %0, %1" : "+r"(v), "+m"(*p)); return v; }

// CHECK-LABEL: <constants>:
// CHECK:       movabsq $0x10000000000, [[R:%r..]]
// CHECK-NEXT:  addq $0x5, (%rdi)
// CHECK-NEXT:  addq $-0x1, (%rdi)
// CHECK-NEXT:  addq [[R]], (%rdi)
// CHECK-NEXT:  andb $0x7f, (%rsi)
// CHECK-NEXT:  orb $-0x38, (%rsi)
// CHECK-NEXT:  shll $0x1f, (%rdx)
// CHECK-NEXT:  movl $0x20, %ecx
// CHECK-NEXT:  shll %cl, (%rdx)
// CHECK-NEXT:  movl $0x9, [[E:%e..]]
// CHECK-NEXT:  addl [[E]], (%rdx)
// CHECK:       movl $0x80000030, %r8d
// CHECK-NEXT:  lfence
// CHECK-NEXT:  movl $0x8, [[O:%e..]]
// CHECK-NEXT:  addl [[O]], (%rdx)
int constants(long *p, unsigned char *q, int *r) {
  add(5, p), add(-1, p), add(1l << 40, p);
  and(~128, q), or(200, q);
  shift(31, r), shift(32, r);
  plain(9, r);
#ifdef __OPTIMIZE__
  move(0x80000030);
#endif
  return in_out(8, r);
}

// The constant of a movabs has 64 bits, as another program may replace it.
// CHECK-LABEL: <wide>:
// CHECK:       movabsq $0x5, %rax
// CHECK-NEXT:  movabsq $0x0, %r9
// CHECK-NEXT:  R_X86_64_64 number+0x8
void wide(void) {
  extern int number;
  asm("movabsq $5, %%rax; movabs $number+8, %%r9" ::: "rax", "r9");
}
