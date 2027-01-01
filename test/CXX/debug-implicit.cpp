// Implicit members are on the line of the definition of the class, and their parameters have no name.
// RUN: lamvil++ -fno-clang -O0 -g -c %s -o %t.o && llvm-dwarfdump --verify %t.o
// RUN: llvm-dwarfdump --debug-info %t.o | FileCheck %s --implicit-check-not='{other}' --implicit-check-not='{argument}'
// RUN: llvm-dwarfdump --debug-line %t.o | FileCheck %s --check-prefix=LINE
struct S;
S *declared;
struct Member {
  Member(const Member &);
};
struct S {
  Member m;
};
S copy(S &s) {
  return s;
}
int call(int (*)(int)), called = call([](int i) { return i; });
// CHECK:      DW_AT_linkage_name ("_ZN1SC2ERKS_")
// CHECK:      DW_AT_decl_line ([[#@LINE-8]])
// CHECK:      DW_AT_name ("this")
// CHECK:      DW_TAG_formal_parameter
// CHECK-NEXT: DW_AT_type ({{.*}} "const S &")
// CHECK-NOT:  DW_AT_name
// CHECK:      DW_AT_artificial

// The lines of copy(), and of the constructor behind it.
// LINE:     0x{{[0-9a-f]+}} [[#@LINE-13]] 0
// LINE-NOT: 0x{{[0-9a-f]+}} 5 0
// LINE:     0x{{[0-9a-f]+}} [[#@LINE-18]] 0
// LINE-NOT: 0x{{[0-9a-f]+}} 5 0
