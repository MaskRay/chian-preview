// The Itanium ABI, 5.1.5.10 <template-arg>: a template as an argument is a <type>, so that of a dependent class is a
// nested name, N T_ 1y E. clang writes "sr T_ 1y", which demanglers read as the types short and T restrict.
// RUN: lamvil++ -fno-clang -std=c++20 -c %s -o %t.o && llvm-nm -j %t.o | FileCheck %s
template <template <class> class> struct TT {};
struct S { template <class> struct y {}; template <template <class> class> static constexpr int v = 1; };
namespace ns { template <class> struct y {}; }
template <template <class> class> constexpr int q = 1;
// CHECK-DAG: {{^}}_Z1aI1SEv2TTINT_1yEES4_NS3_IS2_EE{{$}}
template <class U> void a(TT<U::template y>, TT<U::template y>, typename U::template y<U>) {}
template void a<S>(TT<S::y>, TT<S::y>, S::y<S>);
// The name is substituted if it was in front of arguments before.
// CHECK-DAG: {{^}}_Z1bI1SENT_1yIS0_EE2TTIS2_E{{$}}
template <class U> typename U::template y<S> b(TT<U::template y>) { return {}; }
template S::y<S> b<S>(TT<S::y>);
// CHECK-DAG: {{^}}_Z1cI1SEvPDt1qINT_1yEEE{{$}}
template <class U> void c(decltype(q<U::template y>) *) {}
template void c<S>(const int *);
// clang and g++ agree on the names of the following functions.
// CHECK-DAG: {{^}}_Z1dI1SNS0_1yEEvPDTpl1qIT0_EstT_E{{$}}
template <class U, template <class> class M> void d(decltype(q<M> + sizeof(U)) *) {}
template void d<S, S::y>(unsigned long *);
// CHECK-DAG: {{^}}_Z1eI1SEvPDTplsrT_1vIN2ns1yEEsrS1_1vIS3_EE{{$}}
template <class U> void e(decltype(U::template v<ns::y> + U::template v<ns::y>) *) {}
template void e<S>(int *);
