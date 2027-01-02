// Classes, templates and scopes in .debug_info.
// RUN: lamvil++ -fno-clang -std=c++17 -g -O0 -c %s -o %t.o && llvm-dwarfdump --verify %t.o
// RUN: llvm-dwarfdump --debug-info %t.o | FileCheck %s
// RUN: lamvil++ -fno-clang -std=c++17 -g -O2 -c %s -o %t.o && llvm-dwarfdump --verify %t.o

namespace outer {
inline namespace v1 {
enum class Mode : char { A, B };
template <class T, unsigned long N, Mode M> struct Box {
  T items[N];
  static int count;
  template <class V> V as(V v) const { return v + items[0]; }
};
template <class T, unsigned long N, Mode M> int Box<T, N, M>::count = 9;
}
}
struct Base {
  virtual ~Base() {}
  virtual int id(long) const { return 1; }
};
class Derived : virtual Base, outer::Box<int, 2, outer::Mode::B> {
  int id(long) const override { return 2; }
  Derived(const Derived &);
  Derived(Derived &&) = default;

public:
  Derived() = default;
  static int use(Derived by_address, int (Base::*)(long) const, int Derived::*data);
};
int Derived::use(Derived by_address, int (Base::*)(long) const, int Derived::*data) {
  struct Local {
    int &&r;
  } local{3};
  auto lambda = [&local, this_one = &by_address](decltype(nullptr)) { return local.r; };
  try {
    throw 1;
  } catch (int caught) {
    return lambda(nullptr) + by_address.id(caught);
  }
}
namespace {
outer::Box<short, 1, outer::Mode::A> hidden;
}
double g() { return hidden.as(1.5) + hidden.count; }
template <int, class... T> struct List {};
template <class T, class... U> struct List<0, T, U...> : List<1, U...> {
  T first;
};
List<0, int, char> list;
using namespace outer;

// CHECK:      0x[[DERIVED:[0-9a-f]*]]: DW_TAG_class_type
// CHECK-NEXT: DW_AT_name ("Derived")
// CHECK:      DW_AT_calling_convention (DW_CC_pass_by_reference)
// CHECK:      DW_AT_name ("use")
// CHECK:      DW_AT_name ("by_address")
// CHECK-NEXT: DW_AT_type (0x[[DERIVED]] "Derived")
// CHECK:      DW_AT_location (DW_OP_fbreg {{.*}}, DW_OP_deref)
// CHECK:      DW_AT_type (0x[[METHOD:[0-9a-f]*]] "int (Base::*)(long) const")
// CHECK:      DW_AT_type ({{.*}} "int Derived::*")
// CHECK:      DW_AT_name ("Local")
// CHECK:      DW_AT_type ({{.*}} "int &&")
// CHECK:      DW_TAG_class_type
// CHECK-NEXT: DW_AT_decl_file
// CHECK-NEXT: DW_AT_decl_line (34)
// CHECK:      DW_AT_name ("operator()")
// CHECK:      DW_AT_name ("this")
// CHECK-NEXT: DW_AT_type
// CHECK-NEXT: DW_AT_location
// CHECK-NEXT: DW_AT_artificial
// CHECK:      DW_TAG_member
// CHECK-NEXT: DW_AT_name ("local")
// CHECK:      DW_TAG_member
// CHECK-NEXT: DW_AT_name ("this_one")
// CHECK:      DW_AT_name ("lambda")
// CHECK:      DW_AT_name ("caught")
// CHECK:      DW_AT_location (DW_OP_fbreg
// CHECK:      DW_TAG_inheritance
// CHECK-NEXT: DW_AT_type ({{.*}} "Base")
// CHECK-NEXT: DW_AT_data_member_location (DW_OP_dup, DW_OP_deref, DW_OP_constu 0x28, DW_OP_minus, DW_OP_deref, DW_OP_plus)
// CHECK-NEXT: DW_AT_virtuality
// CHECK:      DW_TAG_inheritance
// CHECK-NEXT: DW_AT_type ({{.*}} "outer::v1::Box<int, 2ul, (outer::v1::Mode)1>")
// CHECK-NEXT: DW_AT_data_member_location (8)
// CHECK:      DW_AT_name ("~Derived")
// CHECK:      DW_AT_artificial
// CHECK:      0x[[ID:[0-9a-f]*]]: DW_TAG_subprogram
// CHECK-NEXT: DW_AT_name ("id")
// CHECK:      DW_AT_decl_line (22)
// CHECK:      DW_AT_vtable_elem_location (DW_OP_constu 0x2)
// CHECK-NEXT: DW_AT_declaration
// CHECK:      0x[[BASE:[0-9a-f]*]]: DW_TAG_structure_type
// CHECK:      DW_AT_name ("_vptr$Base")
// CHECK:      0x[[METHOD]]: DW_TAG_ptr_to_member_type
// CHECK-NEXT: DW_AT_type ({{.*}} "int (const Base *, long)")
// CHECK-NEXT: DW_AT_containing_type (0x[[BASE]] "Base")
// CHECK:      DW_TAG_namespace
// CHECK:      DW_TAG_variable
// CHECK-NEXT: DW_AT_name ("hidden")
// CHECK:      DW_AT_name ("v1")
// CHECK-NEXT: DW_AT_export_symbols
// CHECK:      DW_AT_name ("as<double>")
// CHECK:      DW_TAG_template_type_parameter
// CHECK-NEXT: DW_AT_name ("V")
// CHECK:      DW_TAG_template_value_parameter
// CHECK-NEXT: DW_AT_name ("N")
// CHECK-NEXT: DW_AT_type ({{.*}} "unsigned long")
// CHECK-NEXT: DW_AT_const_value (1)
// CHECK:      0x[[COUNT:[0-9a-f]*]]: DW_TAG_variable
// CHECK-NEXT: DW_AT_name ("count")
// CHECK:      DW_AT_enum_class
// The elements of a pack, which LLDB needs to tell List<1, char> from List<1>.
// CHECK:      DW_AT_name ("List<0, int, char>")
// CHECK:      DW_TAG_template_value_parameter
// CHECK:      DW_TAG_template_type_parameter
// CHECK-NEXT: DW_AT_name ("T")
// CHECK-NEXT: DW_AT_type ({{.*}} "int")
// CHECK:      DW_TAG_template_type_parameter
// CHECK-NEXT: DW_AT_name ("T")
// CHECK-NEXT: DW_AT_type ({{.*}} "char")
// CHECK:      DW_TAG_inheritance
// CHECK:      DW_AT_specification (0x[[ID]] "id")
// CHECK-NEXT: DW_AT_linkage_name ("_ZNK7Derived2idEl")
// CHECK:      DW_AT_name ("decltype(nullptr)")
// CHECK:      DW_AT_specification (0x[[COUNT]] "count")
// CHECK-NEXT: DW_AT_location
// CHECK:      DW_TAG_imported_module
// CHECK-NEXT: DW_AT_import ({{.*}})
