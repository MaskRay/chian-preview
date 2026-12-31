// What stands behind typename has a scope, and in a namespace it is known at once.
// RUN: %S/Inputs/verify.py %s -std=c++20
struct Z {
  using type = int;
};
template <class T> struct V {
  using type = T;
};
namespace N {
struct M;
template <class T> struct W {
  using type = T;
};
}
typename Z z; // expected-error {{expected a qualified name after 'typename'}}
typename V<int> v; // expected-error {{expected a qualified name after 'typename'}}
using X = typename Z; // expected-error {{expected a qualified name after 'typename'}}
int size = sizeof(typename Z); // expected-error {{expected a qualified name after 'typename'}}
template <const typename T> void constants(); // expected-error {{expected a qualified name after 'typename'}}
template <int typename T> void twice(); // expected-error {{expected a qualified name after 'typename'}}
template <class T> struct A : typename V<T>::type { // expected-error {{'typename' is redundant; base classes are implicitly types}}
  typename T a; // expected-error {{expected a qualified name after 'typename'}}
};
template <typename ::None> void global(); // expected-error {{no type named 'None' in the global namespace}}
template <class T> void unused(typename N::None); // expected-error {{no type named 'None' in namespace 'N'}}
template <typename Z::none> void member(); // expected-error {{no type named 'none' in 'Z'}}
template <static int I> void with_storage(); // expected-error {{invalid declaration specifier in template non-type parameter}}
template <mutable int I> void with_mutable(); // expected-error {{invalid declaration specifier in template non-type parameter}}
template <friend int I> void with_friend(); // expected-error {{'friend' used outside of class}}

typename N::M *m;
typename ::N::W<int>::type i;
template <class T, typename T::type I, typename N::W<T>::type *P, typename = typename ::V<T>::type> struct B {};
B<Z, 1, nullptr> b;
template <class T> concept Named = requires {
  typename T::type;
  typename V<T>;
  typename N::W<T>;
};
static_assert(Named<Z>);
template <template <typename> typename T, typename... Ts> struct C {};
C<V, int> c;
