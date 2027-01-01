// Alignments up to 2^31 are kept, which clang 24 drops from 2^29 on and GCC refuses.
// RUN: lamvil++ -fno-clang -fsyntax-only %s
// RUN: not lamvil++ -fno-clang -fsyntax-only -DTOO_LARGE %s 2>&1 | FileCheck %s
struct S {
  char x;
  char y __attribute__((aligned(1 << 29)));
  int z : 3 __attribute__((aligned(1 << 30)));
};
struct __attribute__((aligned(1u << 31))) T { char c; };
static_assert(__builtin_offsetof(S, y) == 1 << 29);
static_assert(sizeof(S) == 1u << 31 && alignof(S) == 1 << 30);
static_assert(alignof(T) == 1u << 31);
#ifdef TOO_LARGE
// CHECK: :[[#@LINE+1]]:{{[0-9]+}}: error: the alignment is greater than 2147483648
alignas(1ull << 32) char d;
#endif
