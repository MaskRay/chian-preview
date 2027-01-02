// A program that only compares the address of a function or variable with null may lack the definition.
// RUN: lamvil -fno-clang -w -O0 -c %s -o %t.o && llvm-nm -u %t.o | FileCheck %s --implicit-check-not=lacking
// RUN: lamvil -fno-clang -w -O0 --target=arm64-apple-macosx15 -c %s -o %t.o && llvm-nm -u %t.o | FileCheck %s --implicit-check-not=lacking
// RUN: lamvil -fno-clang -w -O0 -DMAIN %s -o %t && %t
int lacking(void);
extern int lacking_variable, lacking_array[3];
int negated(void) { return !lacking; }
int chosen(void) { return 0 != &lacking_variable ? 3 : 4; }
int branch(int i) {
  if (lacking_array && i)
    return 5;
  return 6;
}

// A weak symbol can be null, also if only a later declaration makes it weak.
// CHECK-DAG: weak_before
// CHECK-DAG: weak_after
// CHECK-DAG: weak_pragma
int weak_before(void) __attribute__((weak));
int weak_after(void), weak_pragma(void);
int weak(void) { return (weak_before != 0) + (weak_after != 0) + (weak_pragma != 0); }
int weak_after(void) __attribute__((weak));
#pragma weak weak_pragma

#ifdef MAIN
int main(void) { return negated() || chosen() != 3 || branch(1) != 5 || branch(0) != 6 || weak(); }
#endif
