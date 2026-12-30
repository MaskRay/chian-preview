// Rules for declarations of templates.
// RUN: %S/Inputs/verify.py %s -std=c++20
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
namespace parameters {
template <class T = int, class U> struct Missing; // expected-error {{template parameter missing a default argument}}
template <class... T, class U> struct Behind; // expected-error {{template parameter pack must be the last template parameter}}
template <class... T, class U> void behind(U);
template <class... T = int> struct Pack; // expected-error {{template parameter pack cannot have a default argument}}
template <class T, class T> struct Twice; // expected-error {{declaration of 'T' shadows template parameter}}
struct Incomplete;
struct Private {
  constexpr Private(int) {}

private:
  int x = 0;
};
template <Incomplete I> struct A; // expected-error {{non-type template parameter has incomplete type}}
template <Private P> struct B; // expected-error {{of non-type template parameter is not a structural type}}
template <int &&R> struct C; // expected-error {{non-type template parameter has rvalue reference type 'int &&'}}
template <class T, class U = int> struct Later;
template <class T = int, class U> struct Later {};
template <class T = long, class U> struct Later; // expected-error {{template parameter redefines default argument}}
Later<> later;
} // namespace parameters

namespace redeclarations {
template <class T> struct A;
template <class T, class U> struct A; // expected-error {{too many template parameters in template redeclaration}}
template <int N> struct A; // expected-error {{template parameter has a different kind in template redeclaration}}
template <class T> union A; // expected-error {{use of 'A' with tag type that does not match previous declaration}}
int A; // expected-error {{redefinition of 'A' as different kind of symbol}}
int variable;
template <class T> struct variable; // expected-error {{redefinition of 'variable' as different kind of symbol}}
template <class T> requires (sizeof(T) > 1) struct R;
template <class T> struct R; // expected-error {{requires clause differs in template redeclaration}}
template <class T> concept K = true;
template <class T> concept K = false; // expected-error {{redefinition of concept 'K' with different template parameters or requirements}}
template <class T> requires K<T> concept K2 = true; // expected-error {{concept cannot have associated constraints}}
template <class T> using Pointer = T *;
template <class U> using Pointer = U *;
template <class T> using Pointer = T; // expected-error {{type alias template redefinition with different types}}
} // namespace redeclarations

namespace specializations {
template <class T, class U> struct A {};
template <class T, class U> struct A<T, U> {}; // expected-error {{redefinition of 'A'}} expected-error {{class template partial specialization does not specialize any template argument}}
template <class T, class U> struct A<U, T> {}; // expected-error {{class template partial specialization is not more specialized than the primary template}}
template <class T> struct A<int, int> {}; // expected-error {{partial specialization of 'A' does not use any of its template parameters}}
template <class T, class U> struct A<T, int> {}; // expected-error {{class template partial specialization contains a template parameter that cannot be deduced}}
template <class T = int> struct A<T, T> {}; // expected-error {{default template argument in a class template partial specialization}}
template <class T, class U> requires (sizeof(T) > 1) struct A<T, U> {};
template <class T> struct A<T *, typename T::type> {};
template <int N> struct B {};
template <int N> struct B<N + 1> {}; // expected-error {{class template partial specialization contains a template parameter that cannot be deduced}}
template <class T, T N> struct C {};
template <class T> struct C<T, 1> {}; // expected-error {{non-type template argument specializes a template parameter with dependent type}}
template <class T> void f(T) {}
template <class T> void f<T *>(T *) {} // expected-error {{function template partial specialization is not allowed}}
template <> void f(int *, int); // expected-error {{no function template matches function template specialization 'f'}}
template <> using D = int; // expected-error {{explicit specialization of alias templates is not permitted}}
template struct A<char, char>;
template struct A<char, char>; // expected-error {{duplicate explicit instantiation of 'A<char, char>'}}
} // namespace specializations
namespace other {
template struct specializations::A<char, short>; // expected-error {{explicit instantiation of 'A' not in a namespace enclosing 'specializations'}}
template <> struct specializations::A<long, long> {}; // expected-error {{class template specialization of 'A' not in a namespace enclosing 'specializations'}}
} // namespace other
template <class T> void specializations::g(T) {} // expected-error {{out-of-line definition of 'g' does not match any declaration in namespace 'specializations'}}

namespace members {
struct S {
  template <class T> int m; // expected-error {{non-static data member 'm' cannot be declared as a template}}
  template <class T> static int s;
  template <class T> ~S(); // expected-error {{destructor cannot be declared as a template}}
  template <class T> concept K = true; // expected-error {{concept declarations may only appear in global or namespace scope}}
};
template <class T> typedef int Type; // expected-error {{a typedef cannot be a template}}
template <class T> int one, two; // expected-error {{a template declaration can only declare a single entity}}
extern "C" {
template <class T> void linkage(); // expected-error {{templates must have C++ linkage}}
}
template <class T> struct Shadowed {
  void f(int T); // expected-error {{declaration of 'T' shadows template parameter}}
  int T; // expected-error {{declaration of 'T' shadows template parameter}}
};
template struct Shadowed<int>;
} // namespace members

// Without an instance.
namespace shadowed_parameters {
template <class T> struct T {}; // expected-error {{declaration of 'T' shadows template parameter}}
template <class F> void F(); // expected-error {{declaration of 'F' shadows template parameter}}
template <class T, int N> struct A {
  template <class T> void f(); // expected-error {{declaration of 'T' shadows template parameter}}
  static int N; // expected-error {{declaration of 'N' shadows template parameter}}
  void g();
};
template <class T> struct B {
  enum E { a, T }; // expected-error {{declaration of 'T' shadows template parameter}}
};
template <class T> struct C : A<T, 1> {
  using typename A<T, 1>::T; // expected-error {{declaration of 'T' shadows template parameter}}
};
template <class T> struct D {
  using T = int; // expected-error {{declaration of 'T' shadows template parameter}}
};
template <class U, int M> void A<U, M>::g() {
  struct U {}; // expected-error {{declaration of 'U' shadows template parameter}}
}
template <class T> void h() {
  int T; // expected-error {{declaration of 'T' shadows template parameter}}
}
template <class T> void i() {
  auto l = [](auto T) {}; // expected-error {{declaration of 'T' shadows template parameter}}
}
template <class T> void j(int (&a)[1]) {
  auto [T] = a; // expected-error {{declaration of 'T' shadows template parameter}}
}
template <int, int> struct V { static constexpr int v = 1; };
template <template <class> class T> struct Inherits : T<int> {
  using T<int>::T;
};
template <class T, int N> struct Uses : T {
  using T::T;
  using U = typename T::x;
  T *p;
  int a[N * N];
  bool b = 1 > N;
  enum { c = V<1, N>::v, d = N };
  friend T;
  operator T();
  void f(T, unsigned = N) { goto N; N:; }
};
} // namespace shadowed_parameters

namespace arguments {
template <class T> struct A {};
template <int N> struct B {};
template <template <class> class TT> struct C {};
A<> a; // expected-error {{too few template arguments for class template 'A'}}
A<int, int> b; // expected-error {{too many template arguments for class template 'A'}}
A<1> c; // expected-error {{template argument for template type parameter must be a type}}
B<int> d; // expected-error {{template argument for non-type template parameter must be an expression}}
C<int> e; // expected-error {{template argument for template template parameter must be a class template or type alias template}}
} // namespace arguments
