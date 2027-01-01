// Names of expressions, lambdas and unnamed classes.
// RUN: lamvil++ -fno-clang -std=c++17 -w -c %s -o %t && nm %t | FileCheck %s
// Names of expressions without an encoding do not depend on what is in front of the file.
// RUN: printf 'struct Before {};\n#include "%s"\n' > %t.cpp
// RUN: lamvil++ -fno-clang -std=c++17 -w -c %t.cpp -o %t.o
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

// Variable and class templates are the same by each path, and all names have the first one; functions are not.
template <bool> struct Bool {};
namespace origin {
template <class T> constexpr bool variable = true;
template <class T> struct Member {
  static constexpr bool value = true;
};
template <class T> constexpr bool function(T) { return true; }
} // namespace origin
namespace import {
using origin::function;
using origin::Member;
using origin::variable;
} // namespace import
using origin::variable;
// CHECK-DAG: _Z2i1IiEv4BoolIXsr6importE8variableIT_EEE
template <class T> void i1(Bool<import::variable<T>>) {}
// CHECK-DAG: _Z2i2IiEv4BoolIXsr6importE8variableIT_EEE
template <class T> void i2(Bool<origin::variable<T>>) {}
// CHECK-DAG: _Z2i3IiEv4BoolIXsr6importE8variableIT_EEE
template <class T> void i3(Bool<variable<T>>) {}
// CHECK-DAG: _Z2i4IiEv4BoolIXsr6import6MemberIT_EE5valueEE
template <class T> void i4(Bool<import::Member<T>::value>) {}
// CHECK-DAG: _Z2i5IiEv4BoolIXsr6import6MemberIT_EE5valueEE
template <class T> void i5(Bool<origin::Member<T>::value>) {}
// CHECK-DAG: _Z2i6IiEv4BoolIXclsr6importE8functioncvT__EEEE
template <class T> void i6(Bool<import::function(T())>) {}
// CHECK-DAG: _Z2i7IiEv4BoolIXclsr6originE8functioncvT__EEEE
template <class T> void i7(Bool<origin::function(T())>) {}

// An object that is called is known whatever the arguments are.
struct Call {
  template <class T> int operator()(T) const { return 0; }
};
namespace call {
const Call object{};
int (*pointer)(int);
template <class> const Call templ{};
} // namespace call
struct Caller {
  Call field;
  // CHECK-DAG: _ZN6Caller2j1IiEEDTcldtdefpT5fieldfp_EET_
  template <class T> auto j1(T t) -> decltype(field(t)) { return 0; }
};
// CHECK-DAG: _Z2j2IiEDTclL_ZN4callL6objectEEfp_EET_
template <class T> auto j2(T t) -> decltype(call::object(t)) { return 0; }
// CHECK-DAG: _Z2j3IiEDTclL_ZN4call7pointerEEfp_EET_
template <class T> auto j3(T t) -> decltype(call::pointer(t)) { return 0; }
// CHECK-DAG: _Z2j4IiEDTclL_ZN4call5templIiEEEfp_EET_
template <class T> auto j4(T t) -> decltype(call::templ<int>(t)) { return 0; }

// Names of members with a scope, destructors, and new-expressions for arrays. clang leaves out the first bound.
struct Scoped {
  using Self = Scoped;
  int m;
  int g(int);
};
// CHECK-DAG: _Z2k1I6ScopedEDtdtfp_srT_1mES1_
template <class T> auto k1(T t) -> decltype(t.T::m) { return 0; }
// CHECK-DAG: _Z2k2I6ScopedEDTclptfp_srNT_4SelfE1gLi1EEEPS1_
template <class T> auto k2(T *t) -> decltype(t->T::Self::g(1)) { return 0; }
// CHECK-DAG: _Z2k3I6ScopedEDTcldtfp_dnT_EES1_
template <class T> auto k3(T t) -> decltype(t.~T()) {}
// CHECK-DAG: _Z2k4I6ScopedEDTcldtfp_dn6ScopedEET_
template <class T> auto k4(T t) -> decltype(t.~Scoped()) {}
// CHECK-DAG: _Z2l1IiLi3EEDTna_AT0__T_EES0_
template <class T, int N> auto l1(T) -> decltype(new T[N]) { return nullptr; }
// CHECK-DAG: _Z2l2IiEDTgsna_A2_T_ilLi1EEES0_
template <class T> auto l2(T) -> decltype(::new T[2]{1}) { return nullptr; }

void use(int i, Function<int> &f) {
  a1(1), a2(1), a3(1), b1(1), b2(1), c1(1), c2(i), d1(M::f), d2(&M::g), f(1);
  int five[5];
  e1<1, 2>(five), e2<int, char>({}), e3<int, char>({}), e4<int, char>({}), Packs<int, char>::f<long>({});
  f1<Nested>({}), f2<Nested>({}), f3(&i), Static::g1(short(1)), g2(short(1)), g3(short(1)), h1<Array, 1>({});
  i1<int>({}), i2<int>({}), i3<int>({}), i4<int>({}), i5<int>({}), i6<int>({}), i7<int>({});
  Caller().j1(1), j2(1), j3(1), j4(1);
  Scoped s;
  k1(s), k2(&s), k3(s), k4(s), l1<int, 3>(1), l2(1);
}
