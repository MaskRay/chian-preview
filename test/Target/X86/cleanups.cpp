// Cleanups of exceptions and slow paths cost the normal path no registers and no copies.
// RUN: clang++ -w %s -o %t.ref && %t.ref > %t.expected
// RUN: lamvil++ -w -fno-clang -verify %s -o %t.O0 && %t.O0 | diff %t.expected -
// RUN: lamvil++ -w -fno-clang -verify -O2 %s -o %t.O2 && %t.O2 | diff %t.expected -
// RUN: llvm-objdump -d --no-print-imm-hex --no-show-raw-insn %t.O2 | FileCheck %s
#include <cstdio>
#define N __attribute__((noinline))
int next;
struct Part {
  int n;
  N Part() : n(next++) {
    if (n % 5 == 3)
      throw n;
  }
  N ~Part() { printf("~%d\n", n); }
};
// The cleanups compute the addresses of the members again.
struct Whole {
  Part a, b, c, d;
  N Whole();
};
// CHECK-LABEL: <_ZN5WholeC2Ev>:
// CHECK:         movq %rdi, %[[THIS:r[a-z0-9]+]]
// CHECK-NEXT:    callq {{.*}}<_ZN4PartC2Ev>
// CHECK-NEXT:    leaq 4(%[[THIS]]), %rdi
// CHECK-NEXT:    callq {{.*}}<_ZN4PartC2Ev>
// CHECK-NEXT:    leaq 8(%[[THIS]]), %rdi
// CHECK-NEXT:    callq {{.*}}<_ZN4PartC2Ev>
// CHECK-NEXT:    leaq 12(%[[THIS]]), %rdi
// CHECK-NEXT:    callq {{.*}}<_ZN4PartC2Ev>
// CHECK:         retq
// CHECK:         leaq 8(%[[THIS]]), %rdi
// CHECK:         callq {{.*}}<_ZN4PartD2Ev>
Whole::Whole() {}

struct Node {
  long key;
  int left, right, depth;
  char kind;
};
N void grow(Node *n) { printf("grow %ld\n", n->key); }
// Neither the padding nor the constants are written first, and what was stored is not loaded for the copy.
// CHECK-LABEL: <push>:
// CHECK-NOT:     %xmm
// CHECK:         callq {{.*}}<_Z4growP4Node>
// CHECK-NOT:     %xmm
// CHECK:         retq
extern "C" N void push(Node *to, bool full, long key) {
  Node n{key, -1, -1, 0, 'x'};
  if (full)
    grow(&n);
  else
    *to = n;
}

// An iterator is passed and copied as a pointer, so that the loop runs in vectors.
// CHECK-LABEL: <copy_bytes>:
// CHECK:         movups
// CHECK:         retq
struct Iterator {
  const char *p;
  bool operator!=(Iterator other) const { return p != other.p; }
};
extern "C" N void copy_bytes(char *to, Iterator from, Iterator end) {
  for (Iterator i = from; i != end; ++i.p)
    *to++ = *i.p;
}

// a() zeroes the padding, also if the value of the whole object is known.
struct Padded { char c; int i; };
struct Zeroed {
  Padded a;
  int *p;
  constexpr Zeroed(int *p) : a(), p(p) { a.c = 1, a.i = 2; }
};
N void dirty() { volatile char b[256]; for (int i = 0; i < 256; ++i) b[i] = -1; }
template <class T> N int padding(const T &t) { return reinterpret_cast<const unsigned char *>(&t)[1]; }
N int known() { constexpr Zeroed z(&next); return padding(z); }

int main() {
  dirty();
  printf("%d\n", known());
  char bytes[40] = {};
  const char text[] = "The quick brown fox jumps over a dog";
  copy_bytes(bytes, {text}, {text + sizeof text});
  puts(bytes);
  for (int x = 0; x < 5; ++x)
    try {
      Whole w;
      printf("%d\n", w.b.n);
    } catch (int n) {
      printf("caught %d\n", n);
    }
  Node n;
  push(&n, false, 5), push(&n, true, 6);
  printf("%ld %d %d %d %c\n", n.key, n.left, n.right, n.depth, n.kind);
}
