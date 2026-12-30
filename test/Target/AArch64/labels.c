// A label has the underscore of Mach-O; one without it is a name that C cannot have.
// RUN: lamvil -fno-clang -fnew-frontend --target=arm64-apple-macosx15 -c %s -o %t.o
// RUN: llvm-nm %t.o | FileCheck %s
int function(int) __asm("_f");
int bare(int) __asm("g");
extern int variable __asm("_v");
static int internal __asm("_s") = 4;
int defined(int) __asm("_d");
int defined(int x) {
  register int r __asm("x9") = x;
  __asm__("" : "+r"(r));
  return function(r) + bare(x) + variable + internal;
}
// CHECK: T _d
// CHECK-DAG: U _f{{$}}
// CHECK-DAG: d _s{{$}}
// CHECK-DAG: U _v{{$}}
// CHECK-DAG: U g{{$}}
