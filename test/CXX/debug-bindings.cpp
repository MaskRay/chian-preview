// Structured bindings of a tuple-like class whose initializer has a temporary with a destructor: each is a variable.
// RUN: lamvil++ -std=c++20 -fno-clang -g -c %s -o %t.o && llvm-dwarfdump --debug-info %t.o | FileCheck %s
// RUN: lamvil++ -std=c++20 -fno-clang -c %s -o %t.without.o && llvm-objdump -d %t.o | tail -n +4 > %t.code
// RUN: llvm-objdump -d %t.without.o | tail -n +4 | cmp %t.code -
namespace std {
template <class T> struct tuple_size;
template <decltype(sizeof(0)) I, class T> struct tuple_element;
}
struct T {
  int v;
  T(int v) : v(v) {}
  ~T() { v = -1; }
};
struct View {
  const T *t;
  template <int I> T get() const { return T(t->v + I); }
};
template <> struct std::tuple_size<View> { static constexpr int value = 3; };
template <decltype(sizeof(0)) I> struct std::tuple_element<I, View> { using type = T; };
View view(const T &t) { return {&t}; }
// CHECK: DW_AT_name{{.*}}("use")
// CHECK-NOT: DW_AT_name{{.*}}("DC
// CHECK-DAG: DW_AT_name{{.*}}("first")
// CHECK-DAG: DW_AT_name{{.*}}("second")
// CHECK-DAG: DW_AT_name{{.*}}("third")
int use() {
  auto [first, second, third] = view(T(7));
  return first.v + second.v + third.v;
}
