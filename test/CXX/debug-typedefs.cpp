// Typedefs, structured bindings and static data members in .debug_info.
// RUN: lamvil++ -fno-clang -std=c++17 -g -O0 -c %s -o %t.o && llvm-dwarfdump --verify %t.o
// RUN: llvm-dwarfdump --debug-info %t.o | FileCheck %s
// RUN: llvm-dwarfdump --debug-info %t.o | FileCheck %s --check-prefix=PLACE
// RUN: lamvil++ -fno-clang -std=c++17 -g -O2 -c %s -o %t.o && llvm-dwarfdump --verify %t.o

typedef unsigned char Byte;
typedef Byte Row[4];
struct Pair {
  using First = int;
  First first;
  long second;
  static const int limit = -12;
  static constexpr unsigned size = 3;
  static int shared;
};
int Pair::shared = 1;
struct Named {
  int x;
};
struct Refs {
  int bits : 4;
  int &ref;
  int values[2];
};
struct Derived : Named {};

int f(const Byte *const p, Row (&rows)[2], Refs refs) {
  auto [first, second] = Pair{1, 2};
  auto &[bits, ref, values] = refs;
  auto &[v0, v1] = refs.values;
  auto [inherited] = Derived{{9}};
  return first + second + bits + ref + values[0] + v0 + v1 + *p + rows[1][2] + Pair::limit + Pair::size + inherited;
}

// CHECK:      DW_AT_name ("p")
// CHECK-NEXT: DW_AT_type ({{.*}} "const Byte *const")
// CHECK:      DW_AT_name ("rows")
// CHECK-NEXT: DW_AT_type ({{.*}} "Row (&)[2]")
// CHECK:      DW_AT_name ("Byte")
// CHECK-NEXT: DW_AT_type ({{.*}} "unsigned char")
// CHECK:      DW_AT_decl_line (7)
// CHECK:      DW_AT_name ("Row")
// CHECK-NEXT: DW_AT_type ({{.*}} "Byte[4]")
// CHECK:      DW_AT_name ("Pair")
// CHECK:      DW_TAG_typedef
// CHECK-NEXT: DW_AT_name ("First")
// CHECK:      DW_AT_name ("first")
// CHECK-NEXT: DW_AT_type ({{.*}} "Pair::First")
// CHECK:      DW_AT_name ("limit")
// CHECK:      DW_AT_const_value (-12)
// CHECK:      DW_AT_name ("size")
// CHECK:      DW_AT_const_value (3)
// CHECK:      0x[[SHARED:[0-9a-f]*]]: DW_TAG_variable
// CHECK-NEXT: DW_AT_name ("shared")
// CHECK-NOT:  DW_AT_const_value
// CHECK:      DW_AT_declaration
// CHECK:      DW_AT_specification (0x[[SHARED]] "shared")
// CHECK-NEXT: DW_AT_location

// PLACE:      DW_AT_name ("first")
// PLACE:      DW_AT_location (DW_OP_fbreg -[[#PAIR:]])
// PLACE:      DW_AT_name ("second")
// PLACE:      DW_AT_location (DW_OP_fbreg -[[#PAIR-8]])
// A bit-field and a reference have no entry.
// PLACE-NOT:  DW_AT_name ("{{bits|ref}}")
// PLACE:      DW_AT_name ("values")
// PLACE:      DW_AT_location (DW_OP_fbreg -{{[0-9]+}}, DW_OP_deref, DW_OP_plus_uconst 0x10)
// PLACE:      DW_AT_name ("v0")
// PLACE:      DW_AT_location (DW_OP_fbreg -[[#ARRAY:]], DW_OP_deref)
// PLACE:      DW_AT_name ("v1")
// PLACE:      DW_AT_location (DW_OP_fbreg -[[#ARRAY]], DW_OP_deref, DW_OP_plus_uconst 0x4)
// PLACE:      DW_AT_name ("inherited")
// PLACE:      DW_AT_location (DW_OP_fbreg -{{[0-9]+}})

// Parameters look up Token before Trailing<Final> is complete, which needs Parent.
namespace in_bases {
template <class T> struct Impl { template <class U> struct Token { U i; }; };
template <class B> class Trailing : Impl<B> {
  using Parent = typename Trailing::Impl;
public:
  using Parent::Token;
};
struct Final : Trailing<Final> { int f(Token<int> t) { return t.i; } } final_object;
// Named by "Of::", Name of the base is not the typedef itself.
template <class T> struct Has { struct Name { T t; }; };
template <class T> struct Of : Has<T> { typedef typename Of::Name Name; Name *name; };
Of<int> of;
template <class T> struct WithRef { using Ref = const T &; };
template <class T> struct Again : WithRef<T> { using Ref = typename Again::Ref; Ref ref; };
int referenced;
Again<int> again{{}, referenced};
} // namespace in_bases
// CHECK:      DW_AT_name ("Name")
// CHECK-NEXT: DW_AT_type ({{.*}} "in_bases::Has<int>::Name")
// CHECK:      DW_AT_name ("Ref")
// CHECK-NEXT: DW_AT_type ({{.*}} "in_bases::WithRef<int>::Ref")
