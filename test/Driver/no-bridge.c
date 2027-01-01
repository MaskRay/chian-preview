// Without lamvil-bridge, which only a build with LLVM has, clang compiles what lamvil cannot.
// RUN: rm -rf %t && mkdir %t && sh -c 'ln "$(command -v lamvil)" %t/lamvil'
// RUN: %t/lamvil -O2 %s -o %t/a && %t/a
// RUN: %t/lamvil -c %s -o %t/a.o && %t/lamvil %t/a.o -o %t/b && %t/b
// RUN: not %t/lamvil -fno-clang -c %s -o /dev/null 2>&1 | FileCheck %s
// CHECK: attribute 'regcall' is not supported yet
__attribute__((regcall, noinline)) int callee(int x) { return x; }
int main(void) { return callee(0); }
