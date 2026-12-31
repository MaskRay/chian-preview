// Equal blocks that become one belong to the innermost call that both were
// inlined with, and have line 0 if their lines there differ.
// RUN: lamvil -fno-clang -verify -g -O2 -c %s -o %t.o && llvm-dwarfdump --verify %t.o
// RUN: llvm-dwarfdump --debug-line %t.o | FileCheck %s --check-prefix=LINE
// RUN: llvm-dwarfdump --debug-info %t.o | FileCheck %s --implicit-check-not='"first"' --implicit-check-not='"second"'
void use(int);
static int first(int n) {
  use(n);
  return n + 1;
}
static int second(int n) {
  use(n);
  return n + 1;
}
static int choose(int k, int n) {
  if (k & 1)
    return first(n);
  if (k & 2)
    return second(n);
  return 0;
}
int call(int k, int n) {
  int r = choose(k, n);
  return r ^ k;
}
int one_line(int k, int n) {
  return k & 1 ? first(n) : k & 2 ? second(n) : 0;
}
// LINE:     {{^}}0x{{[0-9a-f]+}} 16 {{.*}} is_stmt
// LINE:     {{^}}0x{{[0-9a-f]+}} 18 {{.*}} is_stmt
// LINE:     {{^}}0x{{[0-9a-f]+}} 0 0 0 0 0 0{{ *$}}
// LINE-NOT: {{^}}0x{{[0-9a-f]+}} {{ *}}{{(8|9|12|13|17|19) }}
// LINE:     end_sequence
// LINE:     {{^}}0x{{[0-9a-f]+}} 27 0 0
// LINE-NOT: {{^}}0x{{[0-9a-f]+}} 0 0
// LINE:     end_sequence
// CHECK:      DW_TAG_inlined_subroutine
// CHECK-NEXT: DW_AT_abstract_origin ({{.*}} "choose")
// CHECK:      DW_AT_call_line (23)
// CHECK-NOT:  DW_TAG_inlined_subroutine
