// A static variable that nothing writes is a constant.
// RUN: lamvil -fno-clang -verify -O2 -c %s -o %t.o && llvm-nm %t.o | FileCheck %s --implicit-check-not=folded
// RUN: lamvil -fno-clang -O0 -c %s -o %t.o && llvm-nm %t.o | FileCheck %s --check-prefix=O0
// RUN: lamvil -fno-clang -O2 -DMAIN %s -o %t && %t
// CHECK-DAG: d copied_to
// CHECK-DAG: d escaping
// CHECK-DAG: d in_section
// CHECK-DAG: d partly_written
// CHECK-DAG: r read_only
// CHECK-DAG: d read_volatile
// CHECK-DAG: d stored
// O0: d folded
static const char *folded_pointer = "text";
static struct { int a, b; } folded = {1, 2};
static int read_only[] = {3, 4, 5}, partly_written[] = {6, 7, 8}, stored = 9, escaping = 10;
static volatile int read_volatile = 11;
static long copied_to[9] = {12};
__attribute__((section(".data.named"))) static int in_section = 13;

int constants(void) { return __builtin_strlen(folded_pointer) + folded.b; }
int loads(int i) { return read_only[i] + partly_written[i] + stored + read_volatile + in_section + copied_to[i]; }
void store(int i, const void *p) {
  partly_written[i] = 20, stored = 21;
  __builtin_memcpy(copied_to, p, sizeof copied_to);
}
int *escape(void) { return &escaping; }

#ifdef MAIN
int main(void) {
  long source[9] = {22};
  if (constants() != 6 || loads(0) != 3 + 6 + 9 + 11 + 13 + 12)
    return 1;
  store(0, source), *escape() = 23;
  return loads(0) != 3 + 20 + 21 + 11 + 13 + 22 || *escape() != 23;
}
#endif
