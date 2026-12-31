// Functions in .debug_info have names, those of members and lambdas without one too. Debuggers
// demangle them if the language is C++.
// RUN: lamvil++ -fno-clang -g -c %s -o %t.o && llvm-dwarfdump --verify %t.o
// RUN: llvm-dwarfdump --debug-info %t.o | grep -A1 'DW_AT_language\|DW_AT_name' | FileCheck %s
// CHECK-DAG: DW_AT_language (DW_LANG_C_plus_plus_14)
struct A {
  A();
  ~A();
  operator int() const;
  A &operator+=(int);
};
struct Unnamed {
  struct {
    A a;
  } u;
};
// CHECK-DAG: DW_AT_name ("A"){{[[:space:]].*}}DW_AT_linkage_name ("_ZN1AC2Ev")
A::A() {}
// CHECK-DAG: DW_AT_name ("~A"){{[[:space:]].*}}DW_AT_linkage_name ("_ZN1AD2Ev")
A::~A() {}
// CHECK-DAG: DW_AT_linkage_name ("_ZNK1AcviEv")
A::operator int() const { return 0; }
// CHECK-DAG: DW_AT_name ("operator+="){{[[:space:]].*}}DW_AT_linkage_name ("_ZN1ApLEi")
A &A::operator+=(int) { return *this; }
// CHECK-DAG: DW_AT_name ("operator()"){{[[:space:]].*}}DW_AT_linkage_name ("_ZZ1fvENK3$_0clEv")
// CHECK-DAG: DW_AT_linkage_name ("_ZN7UnnamedUt_C2Ev")
int f() {
  Unnamed u;
  return [] { return 1; }() + (u.u.a += 1);
}
