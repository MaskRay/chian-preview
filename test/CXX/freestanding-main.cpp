// With -ffreestanding, main is an ordinary function with a mangled name.
// RUN: lamvil++ -fno-clang -ffreestanding -c %s -o %t.o && llvm-nm %t.o | FileCheck %s --implicit-check-not=" main"
// RUN: not lamvil++ -fno-clang -ferror-limit=0 -c %s -o %t.o 2>&1 | FileCheck %s --check-prefix=HOSTED
// HOSTED-DAG: error: 'main' must return 'int'
// HOSTED-DAG: error: 'main' cannot be a template
// HOSTED-DAG: error: 'main' is not allowed to be declared static
void main(int) {}
template <class T> T main(T t) { return t; }
static long main(long) { return 2; }
namespace n { int main() { return 2; } }
long call() {
  int main(int, int);
  return main(1, 2) + n::main() + ::main(2L) + ::main<char>('a');
}
// CHECK-DAG: T _Z4maini
// CHECK-DAG: W _Z4mainIcET_S0_
// CHECK-DAG: t _ZL4mainl
// CHECK-DAG: U _Z4mainii
// CHECK-DAG: T _ZN1n4mainEv
