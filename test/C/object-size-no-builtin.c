// With -fno-builtin, a function with the name of one of the C library can return anything.
// RUN: lamvil -fno-clang -O2 -S -emit-llvm %s -o - | FileCheck %s --check-prefixes=CHECK,LIBRARY
// RUN: lamvil -fno-clang -O2 -S -emit-llvm -fno-builtin %s -o - | FileCheck %s --check-prefixes=CHECK,OWN
// RUN: lamvil -fno-clang -O2 -S -emit-llvm -ffreestanding %s -o - | FileCheck %s --check-prefixes=CHECK,OWN
// RUN: lamvil -fno-clang -O2 -S -emit-llvm -fno-builtin-malloc -fno-builtin-strcpy %s -o - | FileCheck %s --check-prefixes=CHECK,OWN
void *malloc(unsigned long);
char *strcpy(char *, const char *);
void use(void *);
// CHECK-LABEL: @allocated(
// LIBRARY: ret i64 24
// OWN:     ret i64 -1
long allocated(void) {
  char *p = malloc(24);
  use(p);
  return __builtin_object_size(p, 0);
}
// CHECK-LABEL: @returned(
// LIBRARY: ret i64 32
// OWN:     ret i64 -1
long returned(const char *s) {
  char a[32], *p = strcpy(a, s);
  use(p);
  return __builtin_object_size(p, 0);
}
