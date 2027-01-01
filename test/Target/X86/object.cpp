// Sections, symbols, groups and unwind tables of the object writer.
// RUN: lamvil++ -O0 -stats -g -c %s -o %t.o 2>&1 | FileCheck %s --check-prefix=STATS
// RUN: readelf -SWg %t.o | FileCheck %s --check-prefix=SEC
// RUN: readelf -p .data.asm -x .debug_gdb_scripts %t.o | FileCheck %s --check-prefix=ASM
// RUN: readelf -sW %t.o | FileCheck %s --check-prefix=SYM
// RUN: readelf -rW %t.o | FileCheck %s --check-prefix=REL
// RUN: llvm-dwarfdump --verify %t.o | FileCheck %s --check-prefix=DWARF
// RUN: llvm-dwarfdump --debug-line %t.o | FileCheck %s --check-prefix=LINE
// RUN: lamvil++ %t.o -o %t && %t | FileCheck %s --check-prefix=OUT
// RUN: lamvil++ -O1 -ffunction-sections -fdata-sections -fPIC -c %s -o %t.o
// RUN: readelf -SW %t.o | FileCheck %s --check-prefix=SPLIT
// RUN: lamvil++ %t.o -o %t -Wl,--gc-sections && %t | FileCheck %s --check-prefix=OUT
// RUN: lamvil++ -O2 -g -ffunction-sections -c %s -o %t.o
// RUN: readelf -SWr %t.o | FileCheck %s --check-prefix=TABLES
// RUN: llvm-dwarfdump --verify %t.o | FileCheck %s --check-prefix=DWARF
// RUN: lamvil++ %t.o -o %t -Wl,--gc-sections && %t | FileCheck %s --check-prefix=OUT

// STATS-NOT:  {{object|front end}}:
// STATS:      stats	functions
// DWARF: No errors.

// SEC-DAG: .text PROGBITS {{.*}} AX
// SEC-DAG: .text._Z6squareIiET_S0_ PROGBITS {{.*}} AXG
// SEC-DAG: .rodata.cst16 PROGBITS {{.*}} 10 AM
// SEC-DAG: .rodata.str1.1 PROGBITS {{.*}} 01 AMS
// SEC-DAG: .data.rel.ro PROGBITS {{.*}} WA
// SEC-DAG: .tdata PROGBITS {{.*}} WAT
// SEC-DAG: .tbss NOBITS {{.*}} WAT
// SEC-DAG: .bss NOBITS {{.*}} WA
// SEC-DAG: named PROGBITS {{.*}} WA
// SEC-DAG: .init_array INIT_ARRAY {{.*}} WA
// SEC-DAG: .init_array.200 INIT_ARRAY {{.*}} WA
// SEC-DAG: .gcc_except_table PROGBITS {{.*}} A
// SEC-DAG: .eh_frame X86_64_UNWIND {{.*}} A
// SEC-DAG: .note.GNU-stack PROGBITS
// SEC-DAG: .data.kept PROGBITS {{.*}} WAR
// SEC-DAG: .debug_gdb_scripts PROGBITS {{.*}} 01 MS 0
// SEC-DAG: .data.asm PROGBITS {{.*}} 00 WA
// SEC:     COMDAT group section {{.*}} [_Z6squareIiET_S0_]

// ASM-DAG: [ 0] a#;"A{{$}}
// ASM-DAG: [ 6] b{{$}}
// ASM-DAG: 0x00000000 04780a00 0500

// SYM-DAG: 4 TLS GLOBAL DEFAULT {{.*}} counter
// SYM-DAG: 4 OBJECT GLOBAL DEFAULT {{.*}} in_section
// SYM-DAG: 4 TLS LOCAL DEFAULT {{.*}} _ZL4seed
// SYM-DAG: 400 OBJECT GLOBAL HIDDEN {{.*}} zeros
// SYM-DAG: FUNC WEAK DEFAULT {{.*}} _Z6squareIiET_S0_
// SYM-DAG: FUNC WEAK DEFAULT {{.*}} other_name
// SYM-DAG: IFUNC GLOBAL DEFAULT {{.*}} chosen
// SYM-DAG: NOTYPE WEAK DEFAULT UND missing
// SYM-DAG: NOTYPE GLOBAL DEFAULT UND puts
// SYM-DAG: NOTYPE WEAK DEFAULT UND not_there
// SYM-DAG: NOTYPE GLOBAL DEFAULT UND printf

// REL-DAG: R_X86_64_64 {{.*}} _Z6squareIiET_S0_ + 0
// REL-DAG: R_X86_64_REX_GOTPCRELX {{.*}} missing - 4
// REL-DAG: R_X86_64_TPOFF32 {{.*}} counter + 0
// REL-DAG: R_X86_64_PC32 {{.*}} .data.rel.ro +

// The brace of main, then its first statement.
// LINE:      [[#@LINE+69]] 0 {{.*}} is_stmt
// LINE-NEXT: [[#@LINE+69]] {{[0-9]+}} {{.*}} prologue_end

// SPLIT-DAG: .text.main PROGBITS
// SPLIT-DAG: .bss.zeros NOBITS
// SPLIT-DAG: .data.rel.ro.table PROGBITS
// SPLIT-DAG: .gcc_except_table.main PROGBITS

extern "C" int printf(const char *, ...);
asm(".globl puts");

// Pointers to members need bit 0.
// TABLES-DAG: .text._ZN4Init5emptyEv PROGBITS {{.*}} AX 0 0 2
// The jump table is in the group of the function, the constant in none.
// TABLES-DAG: .rodata.cst8 PROGBITS {{.*}} 08 AM
// TABLES-DAG: .rodata._Z8dispatchIiEdT_ PROGBITS {{.*}} 000014 00 AG
// TABLES:     section '.rela.rodata._Z8dispatchIiEdT_'
// TABLES-COUNT-5: R_X86_64_PC32 {{.*}} .text._Z8dispatchIiEdT_ +
template <class T> __attribute__((noinline)) double dispatch(T x) {
  switch (x) {
  case 0:
    return printf("zero\n") * 0.375;
  case 1:
    return 5;
  case 2:
    return printf("two\n") + 8;
  case 4:
    return printf("four\n") * 1.25;
  }
  return 0;
}

template <class T> T square(T x) { return x * x; }
struct Init {
  Init(const char *name) { printf("init %s\n", name); }
  void empty();
};
void Init::empty() {}
Init late("late");
__attribute__((init_priority(200))) Init early("early");

__thread int counter = 7;
static __thread int seed;
__attribute__((visibility("hidden"))) int zeros[100];
__attribute__((section("named"))) int in_section = 5;
__attribute__((used, retain)) int kept = 6;
int half(long double x) { return x * 0.5L; }
extern int (*const table[])(int);
int (*const table[])(int) = {square<int>};
extern "C" {
int impl(int x) { return x + 1; }
__attribute__((weak, alias("impl"))) int other_name(int);
static int (*resolve())(int) { return impl; }
__attribute__((ifunc("_ZL7resolvev"))) int chosen(int);
__attribute__((weak)) void missing();
}
// Weak references, unless others name the symbol.
static int absent() __attribute__((weakref("not_there"))), of_impl(int) __attribute__((weakref, alias("impl"))),
    print(const char *, ...) __attribute__((weakref("printf")));

// OUT:      init early
// OUT-NEXT: init late
// OUT-NEXT: 5 0
// OUT-NEXT: 49 0 5 9 2 3 4
// OUT-NEXT: caught 4
// OUT-NEXT: zero
// OUT-NEXT: two
// OUT-NEXT: four
// OUT-NEXT: 1.875 5 12 0 6.25
int main() {
  int values[] = {1, 2, 3, 4};
  print("%d %d\n", of_impl(4), absent ? absent() : 0);
  printf("%d %d %d %d %d %d %d\n", table[0](counter), seed + zeros[99], in_section, square(3), other_name(1), chosen(2),
         values[3]);
  if (missing)
    missing();
  try {
    throw 4;
  } catch (int x) {
    printf("caught %d\n", x);
  }
  double results[5];
  for (int i = 0; i < 5; ++i)
    results[i] = dispatch(i);
  printf("%g %g %g %g %g\n", results[0], results[1], results[2], results[3], results[4]);
}

// Assembler outside of functions that fills sections, such as the gdb scripts of Boost.
asm(".pushsection \".debug_gdb_scripts\", \"MS\",%progbits,1\n.ascii \"\\4x\\n\"\n.byte /* a\n */ 0 /**/\n"
    ".pushsection .data.asm, \"aw\", @progbits; .asciz \"a#;\\\"\\101\", \"b\"; .popsection # comment\n"
    ".short 2+3; .popsection");
