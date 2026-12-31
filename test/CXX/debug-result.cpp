// The pointer to an object in the caller's memory is in its slot before the constructor runs, for debuggers that stop
// there.
// RUN: lamvil++ -fno-clang -std=c++17 -O0 -c -o %t.o %s
// RUN: llvm-objdump -dr --no-show-raw-insn --no-leading-addr --disassemble-symbols=_Z4makev %t.o | FileCheck %s
struct Object {
  Object();
  ~Object();
};
// CHECK:      movq %rdi, -0x10(%rbp)
// CHECK-NEXT: movq %rdi, -0x8(%rbp)
// CHECK:      R_X86_64_PLT32 _ZN6ObjectC1Ev
Object make() {
  Object o;
  return o;
}
