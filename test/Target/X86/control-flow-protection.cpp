// -fcf-protection: endbr64 where indirect jumps and calls lead to, and the property of the object.
// RUN: lamvil++ -fno-clang -verify -O0 -fcf-protection -c %s -o %t.O0 && llvm-objdump -dr --no-show-raw-insn --no-addresses %t.O0 | FileCheck %s
// RUN: lamvil++ -fno-clang -verify -O2 -fcf-protection=full -c %s -o %t.O2 && llvm-objdump -dr --no-show-raw-insn --no-addresses %t.O2 | FileCheck %s
// RUN: llvm-objdump -d --no-addresses %t.O0 | tr '\t' ' ' | tr -s ' ' | FileCheck %s --check-prefix=CALL
// RUN: llvm-objdump -d --no-addresses %t.O2 | tr '\t' ' ' | tr -s ' ' | FileCheck %s --check-prefix=CALL
// RUN: lamvil++ -fno-clang -O2 -fcf-protection -S %s -o - | FileCheck %s --check-prefix=ASM
// RUN: llvm-readobj -n %t.O2 | FileCheck %s --check-prefix=FULL
// RUN: lamvil++ -fno-clang -O2 -fcf-protection=branch -c %s -o %t.branch && llvm-readobj -n %t.branch | FileCheck %s --check-prefix=BRANCH
// RUN: lamvil++ -fno-clang -O2 -fcf-protection=return -c %s -o %t.return && llvm-readobj -n %t.return | FileCheck %s --check-prefix=RETURN
// RUN: llvm-objdump -d %t.return | FileCheck %s --check-prefix=NONE
// RUN: lamvil++ -fno-clang -O2 -fcf-protection -fcf-protection=none -c %s -o %t.none && llvm-readobj -S %t.none | FileCheck %s --check-prefix=NONE
// clang and the bridge.
// RUN: lamvil++ -fclang -O2 -fcf-protection -c %s -o %t.bridge && llvm-readobj -n %t.bridge | FileCheck %s --check-prefix=FULL
// RUN: llvm-objdump -dr --no-show-raw-insn --no-addresses %t.bridge | FileCheck %s
// RUN: llvm-objdump -d --no-show-raw-insn --no-addresses %t.O0 | FileCheck %s --check-prefix=LOCAL
// RUN: llvm-objdump -d --no-show-raw-insn --no-addresses %t.O2 | FileCheck %s --check-prefix=LOCAL
// RUN: lamvil++ -fno-clang -fcf-protection -mshstk -E -dM -x c++ /dev/null | FileCheck %s --check-prefix=MACRO
// RUN: not lamvil++ -fno-clang --target=arm64-apple-macosx15 -fcf-protection -c %s -o %t.arm64 2>&1 | FileCheck %s --check-prefix=ARM64
// RUN: echo 'void f(void (*p)() __attribute__((nocf_check))) { p(); }' > %t.cpp && lamvil -fno-clang -fcf-protection=return -c %t.cpp -o %t.o
// FULL: x86 feature: IBT, SHSTK
// BRANCH: x86 feature: IBT{{$}}
// RETURN: x86 feature: SHSTK{{$}}
// NONE-NOT: {{endbr|property}}
// ASM: notrack jmp r
// MACRO: #define __CET__ 3
// MACRO: #define __SHSTK__ 1
// ARM64: -fcf-protection is not supported yet

void f();
extern "C" int _setjmp(void *) __attribute__((returns_twice));

[[gnu::noinline]] static void called() { f(), f(); }
static void taken() { f(); }
void (*pointer)() = taken;

// The entry and the landing pad.
// CHECK-LABEL: <_Z6handlei>:
// CHECK-NEXT:  endbr64
// CHECK-NOT:   endbr64
// CHECK:       {{ret|jmp}}
// CHECK:       endbr64
// CHECK-NOT:   endbr64
// CHECK:       __cxa_begin_catch
int handle(int i) {
  called();
  try {
    f();
  } catch (int x) {
    return x;
  }
  return i;
}

// CHECK-LABEL: <_Z5twicePv>:
// CHECK-NEXT:  endbr64
// CHECK:       R_X86_64_PLT32 _setjmp
// CHECK-NEXT:  endbr64
int twice(void *buffer) { return _setjmp(buffer) ? 1 : 2; }

// The blocks of a jump table need none.
// CHECK-LABEL: <_Z6chooseii>:
// CHECK-NEXT:  endbr64
// CHECK-NOT:   endbr64
int choose(int i, int n) {
  switch (i) {
  case 0:
    return n * 3;
  case 1:
    return n / 7;
  case 2:
    return n + 5;
  case 3:
    return n ^ 9;
  case 4:
    f();
    return n;
  case 5:
    return n << 4;
  }
  return 0;
}

// CHECK-LABEL: <_Z4lastv>:
void last() {}

// Only direct calls lead to called().
// LOCAL-DAG: <_ZL5takenv>:{{[[:space:]]*}}endbr64
// LOCAL-DAG: <_ZL6calledv>:{{[[:space:]]*}}{{pushq|subq}}

// A function with the attribute has no endbr64, so that calls through a pointer to it need notrack (3e).
#define NOCF __attribute__((nocf_check))
// CHECK-LABEL: <_Z9uncheckedv>:
// CHECK-NOT:   endbr64
// CHECK:       {{ret|jmp}}
NOCF void unchecked() { f(), f(); }
// CHECK-LABEL: <_Z14call_uncheckedPFiiEPFiiEi>:
// CHECK-NEXT:  endbr64
// CALL-LABEL:  <_Z14call_uncheckedPFiiEPFiiEi>:
// CALL:        3e {{(41 )?}}ff {{d.}} callq
// CALL:        {{^[[:space:]]*(41 )?}}ff {{d.}} callq
// ASM-LABEL:   _Z14call_uncheckedPFiiEPFiiEi:
// ASM:         notrack call r11
int call_unchecked(int (*p)(int) NOCF, int (*q)(int), int i) { return p(i) + q(i) + 1; }
// A pointer that is known is a direct call.
// CALL-LABEL:  <_Z13call_directlyv>:
// CALL-NOT:    3e
// CALL:        e8 {{.*}} callq
void call_directly() {
  unchecked();
  f();
}
struct Table { long pad; void (*entry)() NOCF; };
// CALL-LABEL:  <_Z5enterP5Table>:
// CALL:        3e {{(41 )?}}ff {{.*}} {{callq|jmpq}}
void enter(Table *t) { t->entry(); }
// An invoke.
// CALL-LABEL:  <_Z7cleanupP5Table>:
// CALL:        3e {{(41 )?}}ff {{.*}} callq
int cleanup(Table *t) {
  try {
    t->entry();
  } catch (...) {
    return 1;
  }
  return 0;
}
// ASM: .section .note.gnu.property,"a",@note
