// RUN: lamvil -fno-clang -O2 -c %s -o %t.o && llvm-objdump -d --no-show-raw-insn --no-leading-addr %t.o | FileCheck %s
void keep(int *);
int g(int), h(int, int);

// CHECK-LABEL: <shared>:
// CHECK-NOT:     call
// CHECK:         jmp {{.*}} <
// CHECK-NOT:     call
// CHECK:         jmp {{.*}} <
int shared(int x) {
  int r = 0;
  if (x == 1)
    r = g(2);
  else if (x == 2)
    r = h(3, 4);
  return r;
}

// The callee writes the result in memory and returns its address.
// CHECK-LABEL: <in_memory>:
// CHECK-NOT:     call
// CHECK:         jmp {{.*}} <
// CHECK-LABEL: <discarded>:
// CHECK:         call
struct Large { long a[4]; } large(int);
struct Large in_memory(int x) { return large(x + 1); }
void discarded(int x) { large(x); }

// The object is in the frame until keep(&a) returns; an early way out leaves
// before anything has its address.
// CHECK-LABEL: <early>:
// CHECK:         call
// CHECK:         call
// CHECK-NOT:     call
int early(int x) {
  int a = x;
  if (x < 0)
    return g(x);
  keep(&a);
  return g(a);
}
