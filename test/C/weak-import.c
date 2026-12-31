// What a library may lack is a weak reference, a definition is not.
// RUN: lamvil -fno-clang --target=arm64-apple-macosx12 -O2 -c %s -o %t.o && llvm-nm -m %t.o | FileCheck %s --check-prefixes=CHECK,MACHO
// RUN: lamvil -fno-clang -O2 -c %s -o %t.o && llvm-nm %t.o | FileCheck %s --check-prefix=ELF
#define A(...) __attribute__((availability(__VA_ARGS__)))
A(macos, introduced = 14.0) int defined(void);
int defined(void) { return 1; }
// CHECK: {{ }}external _defined
extern int import(void) __attribute__((weak_import));
// CHECK: (undefined) weak external _import
A(ios, introduced = 17.0) A(macos, introduced = 14) int new1(void);
// MACHO: (undefined) weak external _new1
A(macosx, introduced = 12_3, deprecated = 15) int new2(void);
// MACHO: (undefined) weak external _new2
A(macos, introduced = 12.0.1) extern int new3;
// MACHO: (undefined) weak external _new3
A(macos, introduced = 12.0) int old1(void);
// MACHO: (undefined) external _old1
A(macos, introduced = 10.4, deprecated = 13.0) int old2(void);
// MACHO: (undefined) external _old2
A(ios, introduced = 17.0) int other(void);
// MACHO: (undefined) external _other
#pragma clang attribute push(__attribute__((availability(macos, introduced = 14))), apply_to = any(record, function, enum))
int pushed(void);
struct S { int a; };
// MACHO: (undefined) weak external _pushed
#pragma clang attribute pop
#pragma clang attribute push(__attribute__((availability(macos, introduced = 14))), apply_to = record)
int record(void);
// MACHO: (undefined) external _record
#pragma clang attribute pop
// ELF: T defined
// ELF: w import
// ELF: U new1
int test(void) {
  return defined() + (import ? import() : 0) + new1() + new2() + new3 + old1() + old2() + other() + pushed() + record();
}
