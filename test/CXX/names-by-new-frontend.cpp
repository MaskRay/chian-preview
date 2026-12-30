// Names that lib/Parse does not have like clang.
// RUN: lamvil++ -fno-clang -fnew-frontend -std=c++17 -w -c %s -o %t && nm %t | FileCheck %s
// Names of expressions without an encoding do not depend on what is in front of the file.
// RUN: printf 'struct Before {};\n#include "%s"\n' > %t.cpp
// RUN: lamvil++ -fno-clang -fnew-frontend -std=c++17 -w -c %t.cpp -o %t.o
// RUN: nm %t | grep unknown | cut -c18- > %t.names
// RUN: nm %t.o | grep unknown | cut -c18- | diff %t.names -
template <class T> T &&make();
int plain(int);
template <bool, class T> struct If {
  using type = T;
};
template <class T, class D = T> struct Yes {
  static const bool value = true;
};
namespace n {
template <class T, class D = T> struct Yes {
  static const bool value = true;
  template <class U> struct In {
    static const bool value = true;
  };
};
} // namespace n
template <class C, class T> using Require = typename If<C::value, T>::type;

// An alias template names a type in its argument as it is written, without scopes.
// CHECK-DAG: _Z2a1IiEN2IfIXsr3YesIT_EE5valueEiE4typeES1_
template <class F> Require<Yes<F>, int> a1(F) { return 1; }
// CHECK-DAG: _Z2a2IiEN2IfIXsr3YesIT_EE5valueEiE4typeES1_
template <class F> Require<n::Yes<F>, int> a2(F) { return 1; }
// CHECK-DAG: _Z2a3IiEN2IfIXsr2InIT_EE5valueEiE4typeES1_
template <class F> Require<typename n::Yes<F>::template In<F>, int> a3(F) { return 1; }

// Calls whose arguments the alias template gives are known.
template <class C, class P> using Sum = decltype(make<C>() + make<P>());
template <class C, class P> using Called = decltype(make<C>() + plain(P(1)));
// CHECK-DAG: _Z2b1IiEvT_PDTplcl4makeIS0_EEclL_Z4makeIiEOS0_vEEE
template <class C> void b1(C, Sum<C, int> * = nullptr) {}
// CHECK-DAG: _Z2b2IiEvT_PDTplcl4makeIS0_EEclL_Z5plainiEcviLi1EEE
template <class C> void b2(C, Called<C, int> * = nullptr) {}

// clang leaves out the references of casts.
// CHECK-DAG: _Z2c1IiEDTcvT_fp_EOS0_
template <class T> auto c1(T &&x) -> decltype((T &&)x) { return (T &&)x; }
// CHECK-DAG: _Z2c2IiEDTrcKT_fp_ERS0_
template <class T> auto c2(T &x) -> decltype(reinterpret_cast<const T &>(x)) { return x; }

// The value of noexcept(...) belongs to the type also where no pointer has it.
struct M {
  static int f(int) noexcept(sizeof(M) == 1);
  int g(int) noexcept(true);
};
// CHECK-DAG: _Z2d1IDoFiiEEvRT_
template <class F> void d1(F &) {}
// CHECK-DAG: _Z2d2IM1MDoFiiEEvT_
template <class F> void d2(F) {}

// A pack with one element that stands for several.
template <class T, class... X> int invoke(T, X &&...);
template <class T> struct Function {
  T f;
  // CHECK-DAG: _ZNK8FunctionIiEclIJiEEEDTcl6invokedtdefpT1fspcl4makeIT_EEEEDpOS2_
  template <class... X> auto operator()(X &&...) const -> decltype(invoke(f, make<X>()...)) { return 1; }
};

// The size of a pack of an alias template.
template <int> struct Value {};
template <int... I> using CountI = int[sizeof...(I)];
template <class... T> using CountT = Value<sizeof...(T)>;
// CHECK-DAG: _Z2e1IJLi1ELi2EEEvRAsPLi7EXspplT_Li1EEXspT_EE_i
template <int... A> void e1(CountI<7, (A + 1)..., A...> &) {}
// CHECK-DAG: _Z2e2IiJcEEv5ValueIXsPT_DpT0_KS1_EEE
template <class T, class... A> void e2(CountT<T, A..., const T>) {}
// CHECK-DAG: _Z2e3IiJcEEv5ValueIXsPDpRT0_EEE
template <class T, class... A> void e3(CountT<A &...>) {}
// CHECK-DAG: _Z2e4IicEv5ValueIXsZT_EE
template <class T, class U> void e4(CountT<T, U *>) {}
template <class... T> struct Packs {
  // CHECK-DAG: _ZN5PacksIJicEE1fIJlEEEv5ValueIXplsZT_sZT_EE
  template <class... U> static void f(Value<sizeof...(T) + sizeof...(U)>) {}
};

struct Array {
  int b[5][5], c;
};
struct Nested {
  Array a;
  int d;
};
// CHECK-DAG: _Z2f1I6NestedEvDTtlT_di1adi1bdxLi3EdXLi1ELi4ELi9Edi1dLi2EEE
template <class T> void f1(decltype(T{.a.b[3][1 ... 4] = 9, .d = 2})) {}
// CHECK-DAG: _Z2f2I6NestedEvDTtlT_di1aildi1cLi1EEEE
template <class T> void f2(decltype(T{.a = {.c = 1}})) {}
// CHECK-DAG: _Z2f3IPiEDTeqfp_Ll0EET_
template <class T> auto f3(T t) -> decltype(t == __null) { return true; }

// Parentheses keep the types of arguments from finding more functions, if there are several.
int several(int);
short several(short);
struct Static {
  static int several(int);
  static short several(short);
  // CHECK-DAG: _ZN6Static2g1IsEEDTcl7severalcvT__EEES1_
  template <class T> static auto g1(T) -> decltype((several)(T())) { return 1; }
};
// CHECK-DAG: _Z2g2IsEDTcp7severalcvT__EEES0_
template <class T> auto g2(T) -> decltype(((several))(T())) { return 1; }
// CHECK-DAG: _Z2g3IsEDTclL_Z5plainiEcvT__EEES0_
template <class T> auto g3(T) -> decltype((plain)(T())) { return 1; }

// CHECK-DAG: _Z2h1I5ArrayJLi1EEEv5ValueIXu{{[0-9]+}}unknown_{{[0-9_]+}}T_JXspplT0_Li1EEEEEE
template <class T, int... A> using Offset = Value<__builtin_offsetof(T, c) + sizeof...(A)>;
template <class T, int... A> void h1(Offset<T, (A + 1)...>) {}

void use(int i, Function<int> &f) {
  a1(1), a2(1), a3(1), b1(1), b2(1), c1(1), c2(i), d1(M::f), d2(&M::g), f(1);
  int five[5];
  e1<1, 2>(five), e2<int, char>({}), e3<int, char>({}), e4<int, char>({}), Packs<int, char>::f<long>({});
  f1<Nested>({}), f2<Nested>({}), f3(&i), Static::g1(short(1)), g2(short(1)), g3(short(1)), h1<Array, 1>({});
}
