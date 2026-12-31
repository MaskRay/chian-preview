// Destructors run at the closing brace of their block, or at the statement that leaves it. Parameters are where the
// definition has them.
// RUN: lamvil++ -fno-clang -O1 -g -c %s -o %t.o
// RUN: llvm-dwarfdump --debug-info %t.o | grep 'DW_AT_call_line' | FileCheck %s
// RUN: llvm-dwarfdump --debug-info %t.o | FileCheck %s --check-prefix=PARAM
void use(int);
struct A {
  int a;
  ~A() { use(a); }
};
void g() {
  A a{1};
  use(2);
  // CHECK-DAG: DW_AT_call_line ([[#@LINE+1]])
}
int f(int first);
// PARAM:      DW_AT_name ("n")
// PARAM-NEXT: DW_AT_type
// PARAM-NEXT: DW_AT_decl_file
// PARAM-NEXT: DW_AT_decl_line ([[#@LINE+2]])
int f(
    int n) {
  A a{1};
  {
    A b{2};
    use(3);
    // CHECK-DAG: DW_AT_call_line ([[#@LINE+1]])
  }
  while (n) {
    A c{3};
    if (n == 5)
      // CHECK-DAG: DW_AT_call_line ([[#@LINE+2]])
      // CHECK-DAG: DW_AT_call_line ([[#@LINE+1]])
      return 3;
    use(n--);
    // CHECK-DAG: DW_AT_call_line ([[#@LINE+1]])
  }
  // CHECK-DAG: DW_AT_call_line ([[#@LINE+1]])
  return 1;
}
