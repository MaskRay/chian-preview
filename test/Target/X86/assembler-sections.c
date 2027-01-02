// Inline assembly that fills other sections, as in the Linux kernel: the program reads its tables.
// RUN: rm -rf %t && split-file %s %t && cd %t
// RUN: clang -w a.c -o ref && ./ref > expected
// RUN: lamvil -w -fno-clang a.c -o O0 && ./O0 | diff expected -
// RUN: lamvil -w -fno-clang -O2 a.c -o O2 && ./O2 | diff expected -
// RUN: lamvil -w -fno-clang -O2 -fPIE -pie -ffunction-sections a.c -o pie && ./pie | diff expected -

// The bytes and relocations of data are those of clang.
// RUN: clang -w -c b.c -o b.ref.o && lamvil -w -fno-clang -c b.c -o b.o
// RUN: llvm-objdump -s -r -j table -j .strings -j .mixed b.ref.o | tail -n +3 > b.expected
// RUN: llvm-objdump -s -r -j table -j .strings -j .mixed b.o | tail -n +3 | diff b.expected -
// RUN: llvm-nm b.ref.o | sort -k3 > b.names && llvm-nm b.o | sort -k3 | diff b.names -

// RUN: not lamvil -fno-clang -c -DTEXT='".pushsection a,\"a\""' c.c 2>&1 | FileCheck c.c --check-prefix=END
// RUN: not lamvil -fno-clang -c -DTEXT='".long 1f - main"' c.c 2>&1 | FileCheck c.c --check-prefix=LABEL
// RUN: not lamvil -fno-clang -c -DTEXT='".long main - undefined"' c.c 2>&1 | FileCheck c.c --check-prefix=DIFFERENCE
// RUN: not lamvil -fno-clang -c -DTEXT='".skip 2f - 1f; 1: .skip 3 - (2f - 1b); 2:"' c.c 2>&1 | FileCheck c.c --check-prefix=CYCLE
// RUN: not lamvil -fno-clang -c -DTEXT='".macro m a:req\n\\a\n.endm\nm"' c.c 2>&1 | FileCheck c.c --check-prefix=MACRO
// RUN: not lamvil -fno-clang -c -DTEXT='".if 1\nnop"' c.c 2>&1 | FileCheck c.c --check-prefix=IF
// RUN: not lamvil -fno-clang -c -DTEXT='".if 1 == 1\n.error \"text\"\n.endif"' c.c 2>&1 | FileCheck c.c --check-prefix=ERROR
// RUN: not lamvil -fno-clang -c -DTEXT='".incbin \"missing\""' c.c 2>&1 | FileCheck c.c --check-prefix=FILE
// RUN: not lamvil -fno-clang -S -DTEXT='".pushsection a,\"a\"; .long 1; .popsection"' c.c -o - 2>&1 | FileCheck c.c --check-prefix=PRINT

//--- a.c
#include <stdio.h>
#include <string.h>
struct Entry { int from, to; const void *key; unsigned char size, replacement_size; } __attribute__((packed));
extern struct Entry __start_entries[], __stop_entries[];
extern int __start_handlers[], __stop_handlers[];
extern const char __start_notes[], __stop_notes[];
struct Key { int a, b; } keys[3];

// The code has place for the longer one of both instructions.
#define ALTERNATIVE(old, new) "771:" old "\n772: .skip -(((775f-774f)-(772b-771b)) > 0) * ((775f-774f)-(772b-771b)),0x90\n773:" \
  ".pushsection entries,\"aw\"\n .long 771b - .\n .long 774f - .\n .quad %c[key] + %c[n]*8\n .byte 773b-771b, 775f-774f\n .popsection\n" \
  ".pushsection replacement, \"ax\"\n774:" new "\n775:\n .popsection\n"
#define INCREASE(x, k, number) asm(ALTERNATIVE("incl %0", ".byte 0x66, 0x66, 0x66; addl $%c[n], %0") : "+r"(x) : [key] "i"(k), [n] "i"(number))
// The operands are constants after inlining.
#ifdef __OPTIMIZE__
static inline __attribute__((always_inline)) void increase(int *x, struct Key *const key, const int n) { INCREASE(*x, key, n); }
#else
#define increase(x, k, number) INCREASE(*(x), k, number)
#endif
__attribute__((noinline)) int several(int x) {
  for (int i = 0; i < 10; ++i) {
    increase(&x, keys, 0);
    if (x % 3)
      increase(&x, &keys[1], 1);
    else
      x += 5;
  }
  increase(&x, (struct Key *)&keys[1].b, 1);
  return x;
}

// As an exception table: the address of an instruction, and where to go on.
#define HANDLER "\n.pushsection handlers,\"a\"; .balign 4; .long 1b - ., 2b - .; .popsection"
__attribute__((noinline)) long load(const long *p) {
  long r;
  asm volatile("1: movq %1, %0; .byte 0x0f, 0x1f, 0x40, 0x11\n2:" HANDLER : "=r"(r) : "m"(*p));
  return r;
}

// Numbers of registers, with a macro.
#define NUMBER(operand) ".macro number_of reg:req, type:req\n.set .Lfound, 0\n.set .Lnumber, 0\n" \
  ".irp r,rax,rcx,rdx,rbx,rsp,rbp,rsi,rdi,r8\n.ifc \\reg, %%\\r\n.set .Lfound, .Lfound+1\nmovl $(\\type | .Lnumber), %k0\n.endif\n" \
  ".set .Lnumber, .Lnumber+1\n.endr\n.if .Lfound != 1\n.error \"register\"\n.endif\n.endm\n" \
  "number_of type=(1 << 4 | 0), reg=" operand "\n.purgem number_of"
__attribute__((noinline)) int numbers(void) {
  long a, d, s;
  asm(NUMBER("%0") : "=a"(a));
  asm(NUMBER("%0") : "=d"(d));
  asm(NUMBER("%0") : "=S"(s));
  return a | d << 8 | s << 16;
}

// Names of text and operand; the modifiers of constants.
asm(".text; add_4: leal 4(%rdi), %eax; ret; add_8: leal 8(%rdi), %eax; ret");
#define ADD(type, x) ({ int r; asm("call add_%c1" : "=a"(r) : "i"(sizeof(type)), "D"(x) : "cc"); r; })
__attribute__((noinline)) long modifiers(void) {
  long r, here, size;
  asm("leaq %a1, %0; subq %2, %0" : "=&r"(r) : "i"(&keys[1]), "r"(keys));
  asm("leaq 0(%%rip), %0\n1: leaq 1b(%%rip), %1; subq %1, %0; .skip 3, 0x90" : "=&r"(here), "=r"(size));
  asm("movl $%n1, %k0; .org . + 2, 0x90; movslq %k0, %0" : "=r"(size) : "i"(40));
  return r * 10000 + here * 1000 + size;
}

int main(void) {
  printf("%d\n", several(1));
  // The order is that of the blocks.
  for (int i = 0; i != 3 * (__stop_entries - __start_entries); ++i) {
    struct Entry *const e = __start_entries + i % 3;
    if ((char *)e->key - (char *)keys != (int[]){0, 16, 20}[i / 3])
      continue;
    const unsigned char *from = (unsigned char *)&e->from + e->from, *to = (unsigned char *)&e->to + e->to;
    // The register can differ.
    printf("%td %d %d %x %x %x\n", (char *)e->key - (char *)keys, e->size, e->replacement_size, from[e->size - 1], to[0], to[2]);
  }
  long x = 42;
  printf("%ld\n", load(&x));
  for (int *h = __start_handlers; h != __stop_handlers; h += 2) {
    const unsigned char *from = (unsigned char *)h + h[0], *to = (unsigned char *)(h + 1) + h[1];
    printf("%td %x\n", to - from, to[-1]);
  }
  printf("%x %d %d %ld\n", numbers(), ADD(int, 1), ADD(long, 1), modifiers());
}

//--- b.c
// Assembler outside of functions.
int g(void) { return 1; }
extern int alias(void), weak_undefined(void);
int call(void) { return alias() + weak_undefined(); }
asm(".weak alias\n\t.set alias, g");
asm(".weak weak_undefined");
asm(".pushsection table, \"aw\"\n"
    "first: .long g - ., second - first, 1f - 0f; .quad g, second + 4, external\n"
    "0: .org first + 40; .2byte 1f - first, (3 > 2) & 6, 1 + 2 * 3 | 8, 7 == 7 && 2 < 1\n"
    "1: .balign 32; second: .zero 3, 7; .byte (1 << 3) - 1\n"
    ".previous; .popsection");
asm(".pushsection .mixed,\"ax\"; .incbin \"text.txt\"; .incbin \"text.txt\", 4; .incbin \"text.txt\", 2, 3; .balign 8, 0x90; .popsection");
asm(".section .strings,\"aMS\",@progbits,1; .asciz \"GPL\" ; .ascii \"\" \"\\0\" ; .string \"a;b\\n\", \"c\"; .previous");
asm(".section .mixed,\"ax\"; .global mixed; .type mixed, @function; mixed: nop; .balign 16, 0x90; call g; jne mixed; ret; .size mixed, . - mixed; .text");
//--- text.txt
some text
//--- c.c
int main(void) { asm(TEXT); }
// END: text that ends in another section
// LABEL: label '1f'
// DIFFERENCE: difference with a symbol that the text does not define
// CYCLE: labels that depend on themselves
// MACRO: arguments of a macro in 'm'
// IF: directive '.if' without '.endif'
// ERROR: error 'text'
// FILE: file 'missing' of .incbin
// PRINT: sections and labels of inline assembly with -S
