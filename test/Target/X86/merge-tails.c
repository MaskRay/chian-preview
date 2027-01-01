// The blocks that share the end of another one do not depend on the numbers of symbols.
// RUN: lamvil -fno-clang --target=x86_64-linux-gnu -O2 -ffunction-sections -c %s -o %t.1 && lamvil -fno-clang --target=x86_64-linux-gnu -O2 -ffunction-sections -DFIRST -c %s -o %t.2
// RUN: llvm-objdump -dr -j .text.f - < %t.1 > %t.3 && llvm-objdump -dr -j .text.f - < %t.2 | diff %t.3 -
// RUN: FileCheck %s < %t.3
// RUN: llvm-objdump -d --no-show-raw-insn -j .text.gray %t.1 | FileCheck %s --check-prefix=GRAY
// RUN: lamvil -fno-clang --target=arm64-apple-macosx15 -O2 -c %s -o %t.4 && %aarch64-objdump -d --no-show-raw-insn %t.4 | FileCheck %s --check-prefix=ARM64
extern int a, b, c, d, e, g, h;
void use(int *);
#ifdef FIRST
int *first(int i) { return i == 0 ? &h : i == 1 ? &g : i == 2 ? &e : i == 3 ? &d : i == 4 ? &c : i == 5 ? &b : &a; }
#endif
// CHECK-COUNT-1: use
// CHECK-NOT:     use
void f(int x, int *p) {
  switch (x) {
  case 1: p[1] = 1; a = 1; p[20] = 3; use(p); break;
  case 20: p[2] = 1; b = 1; p[20] = 3; use(p); break;
  case 300: p[3] = 1; c = 1; p[20] = 3; use(p); break;
  case 4000: p[4] = 1; d = 1; p[20] = 3; use(p); break;
  case 60: p[5] = 1; e = 1; p[20] = 3; use(p); break;
  case 700: p[6] = 1; g = 1; p[20] = 3; use(p); break;
  case 8000: p[7] = 1; h = 1; p[20] = 3; use(p); break;
  case 50000: p[9] = 7; break;
  default: p[10] = 8; break;
  }
  p[0] = 0;
}

struct color {
  unsigned short red, green, blue, luminance;
  char is_gray, is_set;
};
// If all of a block is shared and the branch in front falls into it, that is inverted:
// je next; jmp to; next: => jne to; next:
// GRAY:      <gray>:
// GRAY:      cmpw
// GRAY-NEXT: je
// GRAY-NEXT: xorl %eax, %eax
// GRAY:      cmpw
// GRAY-NEXT: jne {{.*}} <gray+0xc>
// GRAY-NEXT: movw %ax, 0x6(%rdi)
void gray(struct color *c) {
  if (c->red == c->green && c->green == c->blue) {
    c->luminance = c->red;
    c->is_gray = c->is_set = 1;
  } else {
    c->is_gray = c->is_set = 0;
  }
}

struct node {
  struct node *next, *child;
  int rank;
};
// ARM64-LABEL: <_check>:
// ARM64:       cbz x0
// ARM64-NEXT:  str w1, [sp]
// ARM64:       cbnz w1, {{.*}} <_check+0x18>
// ARM64-NEXT:  mov x0, #0x1
int check(const struct node *h, int rank) {
  if (!h && rank == 0)
    return 1;
  int sum = 0;
  const struct node *p = h;
  do {
    sum += p->rank + 1;
    if (!check(p->child, p->rank))
      return 0;
    p = p->next;
  } while (p != h);
  return sum == rank;
}
