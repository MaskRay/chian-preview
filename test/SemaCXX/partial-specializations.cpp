// Partial and explicit specializations.
// RUN: %S/Inputs/verify.py %s -std=c++20
namespace own_arguments {
template <class T, class U> struct A {};
template <class T, class U> struct A<T, U> {}; // expected-error {{class template partial specialization does not specialize any template argument; to define the primary template, remove the template argument list}} // expected-error {{redefinition of 'A'}}
template <class T, class U> struct A2;
template <class T, class U> struct A2<T, U> {}; // expected-error {{class template partial specialization does not specialize any template argument; to define the primary template, remove the template argument list}}
template <class T, class U> struct A3 {};
template <class T, class U> struct A3<T, U>; // expected-error {{class template partial specialization does not specialize any template argument; to declare the primary template, remove the template argument list}}
template <class... T> struct P {};
template <class... T> struct P<T...> {}; // expected-error {{class template partial specialization does not specialize any template argument; to define the primary template, remove the template argument list}} // expected-error {{redefinition of 'P'}}
template <int N> struct V {};
template <int N> struct V<N> {}; // expected-error {{class template partial specialization does not specialize any template argument; to define the primary template, remove the template argument list}} // expected-error {{redefinition of 'V'}}
template <template <class> class X> struct TT {};
template <template <class> class X> struct TT<X> {}; // expected-error {{class template partial specialization does not specialize any template argument; to define the primary template, remove the template argument list}} // expected-error {{redefinition of 'TT'}}
template <class T, class U> struct Swapped {};
template <class T, class U> struct Swapped<U, T> {}; // expected-error {{class template partial specialization is not more specialized than the primary template}}
template <class T, class U> struct Constrained {};
template <class T, class U> requires (sizeof(T) > 1) struct Constrained<T, U> {};
template <class T> int v = 0;
template <class T> int v<T> = 1; // expected-error {{variable template partial specialization does not specialize any template argument; to define the primary template, remove the template argument list}}
template <class T, class U> int w = 0;
template <class T, class U> int w<U, T> = 1; // expected-error {{variable template partial specialization is not more specialized than the primary template}}
template <class T, class U> int w<T, T> = 1; // expected-error {{variable template partial specialization contains a template parameter that cannot be deduced; this partial specialization will never be used}}
template <class T> int w<int, int> = 1; // expected-error {{partial specialization of 'w' does not use any of its template parameters}}
template <class T = int> int w<T *, int> = 1;
} // namespace own_arguments

namespace unused_parameters {
template <class T, class U = int> struct A {};
template <class T> struct A<int, int> {}; // expected-error {{partial specialization of 'A' does not use any of its template parameters}}
template <class T, int N, template <class> class X> struct A<long, short>; // expected-error {{partial specialization of 'A' does not use any of its template parameters}}
} // namespace unused_parameters

namespace not_deduced {
template <class T, class U> struct A {};
template <class T, class U> struct A<T, int> {}; // expected-error {{class template partial specialization contains a template parameter that cannot be deduced; this partial specialization will never be used}}
template <class T, class U, class V> struct A<T, long> {}; // expected-error {{class template partial specialization contains template parameters that cannot be deduced; this partial specialization will never be used}}
template <class T> struct A<typename T::type, int> {}; // expected-error {{class template partial specialization contains a template parameter that cannot be deduced; this partial specialization will never be used}}
template <class T> struct A<T *, typename T::type> {};
template <class T> struct Outer { template <class U> struct Inner {}; struct Plain {}; };
template <class T> struct A<Outer<T>, typename Outer<T>::Plain> {};
template <class T> struct A<int, typename Outer<T>::Plain> {}; // expected-error {{class template partial specialization contains a template parameter that cannot be deduced; this partial specialization will never be used}}
template <class T, class U> struct A<int, typename Outer<T>::template Inner<U>> {}; // expected-error {{class template partial specialization contains template parameters that cannot be deduced; this partial specialization will never be used}}
template <int N> struct B {};
template <int N> struct B<N + 1> {}; // expected-error {{class template partial specialization contains a template parameter that cannot be deduced; this partial specialization will never be used}}
template <int N, int M> struct B<N + M> {}; // expected-error {{class template partial specialization contains template parameters that cannot be deduced; this partial specialization will never be used}}
template <int N, class T> struct C {};
template <int N> struct C<N, int[N]> {};
template <int N> struct C<0, int[N]> {};
template <int N> struct C<N + 1, int[N]> {};
template <int N> struct C<1, int[N + 1]> {}; // expected-error {{class template partial specialization contains a template parameter that cannot be deduced; this partial specialization will never be used}}
template <class T> struct C<sizeof(T), T *> {};
template <class T> struct C<2, decltype(T())> {}; // expected-error {{class template partial specialization contains a template parameter that cannot be deduced; this partial specialization will never be used}}
template <class... T> struct P {};
template <class... T, class U> struct P<U, T...> {};
template <class... T, class U> struct P<T..., U> {}; // expected-error {{class template partial specialization contains template parameters that cannot be deduced; this partial specialization will never be used}}
template <class T, class... U> struct P<P<T, U...>, U...> {};
template <class T, class... U> struct P<P<U..., T>, U...> {}; // expected-error {{class template partial specialization contains a template parameter that cannot be deduced; this partial specialization will never be used}}
template <class R, class... T> struct P<R (*)(T..., int), T...> {};
template <class R, class... T> struct P<R (T...)> {};
template <class R, class C, class... T> struct P<R (C::*)(T...) const> {};
template <class R, class C, class... T, bool N> struct P<R (C::*)(T...) const noexcept(N)> {};
} // namespace not_deduced

namespace aliases {
template <class T, class U> struct A {};
template <class T> using Id = T;
template <class T> using Void = void;
template <class T> using Pointer = T *;
template <class...> using void_t = void;
template <class T> using Type = typename T::type;
template <class T> struct A<T, void_t<typename T::type>> {};
template <class T> struct A<Id<T>, int> {};
template <class T> struct A<Pointer<T>, long> {};
template <class T> struct A<short, Type<T>> {}; // expected-error {{class template partial specialization contains a template parameter that cannot be deduced; this partial specialization will never be used}}
template <class T, class U> struct A<Id<T>, Id<U>> {}; // expected-error {{class template partial specialization does not specialize any template argument; to define the primary template, remove the template argument list}} // expected-error {{redefinition of 'A'}}
} // namespace aliases

namespace types_of_values {
template <class T, T N> struct A {};
template <class T> struct A<T, 1> {}; // expected-error {{non-type template argument specializes a template parameter with dependent type 'T'}}
template <class T> struct A<T, T()> {}; // expected-error {{template argument for non-type template parameter}}
template <> struct A<int, 1> {};
template <int N> struct A<int, N> {};
template <int N> struct A<int, N + 2> {}; // expected-error {{non-type template argument specializes a template parameter with dependent type 'T'}}
template <class T, T... N> struct Seq {};
template <class T, T N> struct Seq<T, N> {};
template <class T> struct Seq<T, 0, 1> {}; // expected-error {{non-type template argument specializes a template parameter with dependent type 'T'}}
template <class T> struct Seq<T> {};
template <class T, T *P> struct Ptr {};
template <class T> struct Ptr<T, nullptr> {}; // expected-error {{non-type template argument specializes a template parameter with dependent type '}}
template <class T, T N = 0> struct Def {};
template <class T> struct Def<T *> {}; // expected-error {{non-type template argument specializes a template parameter with dependent type 'T'}}
template <auto N> struct Auto {};
template <int N> struct Auto<N> {};
template <class T, T N> struct Auto<N> {}; // expected-error {{class template partial specialization is not more specialized than the primary template}}
template <class T, T *N> struct Auto<N> {};
template <auto N> struct Auto<N> {}; // expected-error {{class template partial specialization does not specialize any template argument; to define the primary template, remove the template argument list}} // expected-error {{redefinition of 'Auto'}}
template <class T, int (T::*P)()> struct M {};
template <class T> struct M<T, &T::f> {}; // expected-error {{type of specialized non-type template argument depends on a template parameter of the partial specialization}}
template <class T> struct M<T, nullptr> {}; // expected-error {{non-type template argument specializes a template parameter with dependent type 'int (}}
template <class T, int N> struct Arr {};
template <class T> struct Arr<T, sizeof(T)> {};
template <class T> struct Arr<T, T::value> {}; // expected-error {{type of specialized non-type template argument depends on a template parameter of the partial specialization}}
} // namespace types_of_values
namespace constraints {
template <class T> concept Big = sizeof(T) > 1;
template <class T> concept Huge = Big<T> && sizeof(T) > 100;
template <class T> struct A {};
template <Big T> struct A<T> {};
template <Huge T> struct A<T> {};
template <Big T> struct B {};
template <Big T> struct B<T> {}; // expected-error {{class template partial specialization is not more specialized than the primary template}}
template <Huge T> struct B<T> {};
template <class T> struct B<T *> {};
template <class T> struct B<T &> {};
template <class T> requires Big<T> struct C {};
template <class T> requires Big<T> struct C<T> {}; // expected-error {{class template partial specialization is not more specialized than the primary template}}
template <class T> struct C<T> {}; // expected-error {{class template partial specialization does not specialize any template argument; to define the primary template, remove the template argument list}} // expected-error {{requires clause differs in template redeclaration}}
template <class T, class U> struct D {};
template <Big T, class U> struct D<U, T> {}; // expected-error {{class template partial specialization is not more specialized than the primary template}}
} // namespace constraints

namespace members {
struct S {
  template <class T, class U> struct A {};
  template <class T, class U> struct A<T, U> {}; // expected-error {{class template partial specialization does not specialize any template argument; to define the primary template, remove the template argument list}} // expected-error {{redefinition of 'A'}}
  template <class T> struct A<int, int> {}; // expected-error {{partial specialization of 'A' does not use any of its template parameters}}
  template <class T, class U> struct A<T, int> {}; // expected-error {{class template partial specialization contains a template parameter that cannot be deduced; this partial specialization will never be used}}
  template <class T = int> struct A<T, T> {}; // expected-error {{default template argument in a class template partial specialization}}
  template <class T, class U> struct A<U, T> {}; // expected-error {{class template partial specialization is not more specialized than the primary template}}
  template <class T, class U> static constexpr int v = 0;
  template <class T, class U> static constexpr int v<U, T> = 0; // expected-error {{variable template partial specialization is not more specialized than the primary template}}
  template <class T> static constexpr int v<int, int> = 0; // expected-error {{partial specialization of 'v' does not use any of its template parameters}}
};
template <class X> struct D {
  template <class T, class U> struct A {};
  template <class T, class U> struct A<T, U> {}; // expected-error {{class template partial specialization does not specialize any template argument; to define the primary template, remove the template argument list}} // expected-error {{redefinition of 'A'}}
  template <class T = int> struct A<T, T> {}; // expected-error {{default template argument in a class template partial specialization}}
  template <class T> struct A<X, T> {};
  template <class T, T N> struct V {};
  template <X N, int M> struct W {};
  template <int M> struct W<1, M> {};
  template <int M> struct W<M, 1> {};
};
D<int> d;
} // namespace members

namespace friends {
template <class T, class U> struct A {};
struct S {
  template <class T> friend struct A<T, int>; // expected-error {{partial specialization cannot be declared as a friend}}
  template <class T, class U> friend struct A;
  friend struct A<int, int>;
  template <> friend struct A<int, long>; // expected-error {{template specialization declaration cannot be a friend}}
};
template <class V> struct D {
  template <class T> friend struct A<T, V>; // expected-error {{partial specialization cannot be declared as a friend}}
  friend struct A<V, int>;
};
} // namespace friends

namespace tags {
template <class T> struct A {};
template <class T> union A<T *> {}; // expected-error {{use of 'A' with tag type that does not match previous declaration}}
template <> union A<int> {}; // expected-error {{use of 'A' with tag type that does not match previous declaration}}
template <> class A<long> {};
template <class T> union U {};
template <class T> struct U<T *> {}; // expected-error {{use of 'U' with tag type that does not match previous declaration}}
template <> union U<int> {};
template <class T> struct Primary;
template <class T> union Primary<T *>; // expected-error {{use of 'Primary' with tag type that does not match previous declaration}}
} // namespace tags

namespace again {
template <class T, class U> struct A {};
template <class T> struct A<T, int>;
template <class T> struct A<T, int> {};
template <class U> struct A<U, int> {}; // expected-error {{redefinition of 'A<U, int>'}}
template <class U> struct A<U, int>;
template <class T> struct A<T *, int> {};
template <> struct A<int, int> {};
template <> struct A<int, int> {}; // expected-error {{redefinition of 'A<int, int>'}}
template <> struct A<int, int>;
template <class T, class U> int v = 0;
template <class T> int v<T, int> = 0;
template <class T> int v<T, int> = 0; // expected-error {{redefinition of 'v<T, int>'}}
template <> int v<int, int> = 0;
template <> int v<int, int> = 0; // expected-error {{redefinition of 'v<int, int>'}}
} // namespace again

namespace no_template {
struct Plain {};
template <class T> struct Plain<T *> {}; // expected-error {{explicit specialization of non-template struct 'Plain'}} // expected-error {{redefinition of 'Plain' as different kind of symbol}}
template <class T> struct Unknown<T *> {}; // expected-error {{explicit specialization of undeclared template struct 'Unknown'}}
template <class T> void f(T) {}
template <class T> void f<T *>(T *) {} // expected-error {{function template partial specialization is not allowed}}
template <class T> void f<int>(int, T); // expected-error {{function template partial specialization is not allowed}}
template <class T> void unknown<T *>(T *) {} // expected-error {{function template partial specialization is not allowed}}
template <template <class> class X> struct TT { template <class T> struct X<T *> {}; }; // expected-error {{cannot specialize a template template parameter}}
struct S {
  template <class T> void f(T);
  template <class T> void f<T *>(T *); // expected-error {{function template partial specialization is not allowed}}
  template <class T> friend void no_template::f<T *>(T *); // expected-error {{function template partial specialization is not allowed}}
  template <class T> friend void f<T *>(T *); // expected-error {{function template partial specialization is not allowed}}
};
template <class T> void S::f<T *>(T *) {} // expected-error {{function template partial specialization is not allowed}}
} // namespace no_template

namespace wrong_arguments {
template <class T, int N> struct A {};
template <class T> struct A<T, T> {}; // expected-error {{template argument for non-type template parameter must be an expression}}
template <class T> struct A<T, 1, 2> {}; // expected-error {{too many template arguments for class template 'A'}}
template <int N> struct A<N, N> {}; // expected-error {{template argument for template type parameter must be a type}}
template <class T> struct A<Unknown<T>, 1> {}; // expected-error {{use of undeclared identifier 'Unknown'}}
A<int, 1> a;
} // namespace wrong_arguments

namespace explicit_ones {
template <class T, int N> struct A {};
struct B {};
struct C;
template <> struct C<int> {}; // expected-error {{explicit specialization of non-template struct 'C'}}
C c;
template <class T> void f(T) {}
template <> void f(int) {}
template <> void f(int) {} // expected-error {{redefinition of 'f<int>'}}
template <> void f(long);
template <> void f(long) {}
template <> void f(long);
template <class T> struct S { void g(); static int s; struct In; enum E : int; };
template <> void S<int>::g() {}
template <> void S<int>::g() {} // expected-error {{redefinition of 'g'}}
template <> int S<int>::s = 1;
template <> int S<int>::s = 1; // expected-error {{redefinition of 's'}}
template <> int S<long>::s;
template <> int S<long>::s = 1;
template <> struct S<int>::In {};
template <> struct S<int>::In {}; // expected-error {{redefinition of 'In'}}
template <> enum S<int>::E : int { a1 };
template <> enum S<int>::E : int { a1 }; // expected-error {{redefinition of 'E'}}
template <class T, class U> struct D {};
template <class T> struct D<int, T>;
template <class T> struct D<int, T> { int x; };
template <class T> struct D<int, T>;
D<int, long> d{1};
template <> struct S<char>;
template <> struct S<char> {};
template <> struct S<char>;
S<short> used;
template <> struct S<short> {}; // expected-error {{explicit specialization of 'explicit_ones::S<short>' after instantiation}}
template <class T> constexpr int v = 0;
template <> constexpr int v<int> = 1;
template <> constexpr int v<int> = 1; // expected-error {{redefinition of 'v<int>'}}
static_assert(v<long> == 0);
template <> constexpr int v<long> = 1; // expected-error {{explicit specialization of 'v' after instantiation}}
} // namespace explicit_ones

namespace packs_for_one_parameter {
template <class> struct A;
template <class... T> struct A<T...> {}; // expected-error {{class template partial specialization is not more specialized than the primary template}}
template <class T, class... U> struct B;
template <class... U> struct B<U...> {}; // expected-error {{class template partial specialization is not more specialized than the primary template}}
template <class... U> struct B<int, U...> {};
template <class... T> struct C;
template <class T> struct C<T> {};
template <class T, class... U> struct C<T, U...> {};
} // namespace packs_for_one_parameter

// [temp.deduct.type]/20: "size_t N" is not deduced from the "int" of array. clang deduces it in a class template, so it
// does not see this.
#ifdef __lamvil__
namespace other_value_types {
template <class, int> struct array;
template <class T> struct size {};
template <class T, decltype(sizeof 0) N> struct size<array<T, N>> { static const int value = N; };
int n = size<array<int, 3>>::value; // expected-error {{no member named 'value' in 'other_value_types::size<other_value_types::array<int, 3>>'}}
} // namespace other_value_types
#endif
