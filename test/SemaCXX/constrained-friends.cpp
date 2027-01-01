// Friends with constraints that a class defines twice, or two instances of it.
// RUN: %S/Inputs/verify.py %s -std=c++20
template <class T> concept C = true;
namespace n0 { template <class T> struct A { friend void f() requires true {} }; A<int> a; A<char> b; }
namespace n1 { template <class T> struct A { friend void f() requires true {} }; A<int> a; }
namespace n2 { template <class T> struct A { friend void f() requires true {} friend void f() requires true {} }; A<int> a; } // expected-error {{redefinition of 'f'}}
namespace n3 { template <class T> struct A { friend void f() requires C<T> {} }; A<int> a; A<char> b; }
namespace n4 { template <class T> struct A { friend void f() requires C<T> {} friend void f() requires C<T> {} }; A<int> a; } // expected-error {{redefinition of 'f'}}
namespace n5 { template <class T> struct A { friend void f() requires C<T> {} friend void f() requires (sizeof(T) > 0) {} }; A<int> a; }
namespace n6 { template <class T> struct A { friend void f() requires C<int> {} }; A<int> a; A<char> b; }
namespace n7 { template <class T> struct A { friend void f(A) requires C<T> {} }; A<int> a; A<char> b; }
namespace n8 { template <class T> struct A { friend void f(A) requires C<T> {} friend void f(A) requires C<T> {} }; A<int> a; } // expected-error {{redefinition of 'f'}}
namespace n9 { template <class T> struct A { template <class U> friend void f() requires true {} }; A<int> a; A<char> b; } // expected-error {{redefinition of 'f'}}
namespace n10 { template <class T> struct A { template <class U> friend void f() requires C<U> {} }; A<int> a; A<char> b; } // expected-error {{redefinition of 'f'}}
namespace n11 { template <class T> struct A { template <C U> friend void f() {} }; A<int> a; A<char> b; } // expected-error {{redefinition of 'f'}}
namespace n12 { template <class T> struct A { template <class U> requires C<U> friend void f() {} }; A<int> a; A<char> b; } // expected-error {{redefinition of 'f'}}
namespace n13 { template <class T> struct A { template <class U> requires C<U> friend void f() {} template <class U> requires C<U> friend void f() {} }; A<int> a; } // expected-error {{redefinition of 'f'}}
namespace n14 { template <class T> struct A { template <class U> friend void f() requires C<U> {} template <class U> friend void f() requires C<U> {} }; A<int> a; } // expected-error {{redefinition of 'f'}}
namespace n15 { template <class T> struct A { template <class U> requires C<T> friend void f() {} }; A<int> a; A<char> b; }
namespace n16 { template <class T> struct A { template <class U> requires C<T> friend void f() {} template <class U> requires C<T> friend void f() {} }; A<int> a; } // expected-error {{redefinition of 'f'}}
namespace n17 { template <class T> struct A { template <class U> friend void f() requires C<T> {} }; A<int> a; A<char> b; }
namespace n18 { template <class T> struct A { template <class U> friend void f() requires C<T> {} template <class U> friend void f() requires C<T> {} }; A<int> a; } // expected-error {{redefinition of 'f'}}
namespace n19 { template <class T> struct A { template <C U> friend void f() {} template <C U> friend void f() {} }; A<int> a; } // expected-error {{redefinition of 'f'}}
namespace n20 { template <class T> struct A { template <class U> friend void f() {} }; A<int> a; A<char> b; } // expected-error {{redefinition of 'f'}}
namespace n21 { template <class T> struct A { template <class U> friend void f() {} template <class U> friend void f() {} }; A<int> a; } // expected-error {{redefinition of 'f'}}
namespace n22 { template <class T> struct A { friend void f() {} friend void f() {} }; A<int> a; } // expected-error {{redefinition of 'f'}}
namespace n23 { template <class T> struct A { friend void f() {} }; A<int> a; A<char> b; } // expected-error {{redefinition of 'f'}}
namespace n24 { struct A { friend void f(A) requires true {} }; } // expected-error {{non-templated function cannot have a requires clause}}
namespace n25 { template <class T> struct A { friend void f() requires true; }; A<int> a; A<char> b; } // expected-error {{non-template friend declaration with a requires clause must be a definition}}
namespace n26 { template <class T> struct A { struct B { friend void f() requires C<T> {} }; }; A<int>::B a; A<char>::B b; }
namespace n27 { template <class T> struct A { struct B { friend void f() requires true {} }; }; A<int>::B a; A<char>::B b; }
namespace n28 { template <class T> struct A { struct B { template <class U> friend void f() requires true {} }; }; A<int>::B a; A<char>::B b; } // expected-error {{redefinition of 'f'}}
namespace n29 { template <class T> struct A { struct B { template <C U> friend void f() {} }; }; A<int>::B a; A<char>::B b; } // expected-error {{redefinition of 'f'}}
namespace n30 { template <class T> struct A { friend int operator<(A, A) requires C<T> { return 0; } friend int operator<=(A, A) requires C<T> { return 0; } friend int f(A, A) requires C<T> { return 0; } friend int g(A, A) requires C<T> { return 0; } }; int a = A<int>() < A<int>(); }
namespace n31 { template <class T> struct A { friend int operator<(A, A) requires C<T> { return 0; } friend int operator<(A, A) requires C<T> { return 0; } }; A<int> a; } // expected-error {{redefinition of 'operator<'}}
namespace n32 { template <class T> struct A { template <class U> friend int operator<(A, U) requires C<T> { return 0; } template <class U> friend int operator<=(A, U) requires C<T> { return 0; } }; int a = A<int>() < 1; }
namespace n33 { template <class T> struct A { friend int operator<(A, A) { return 0; } friend int operator<=(A, A) { return 0; } }; int a = A<int>() < A<int>(); }
// The parameters of the friend depend on its own list only, also if their types name the class template.
namespace own_parameters {
template <class T> void c(T);
template <class T> struct S {
  template <class U, class V> friend U f1(S<V> x) requires requires(U &u) { c(x), c(u); };
  template <class U, class V> friend U f2(S<V> x) requires(sizeof(x) > sizeof(S<V>));
  template <class U, class V> friend U f3(U x) requires(sizeof(S) > 1); // expected-error {{friend declaration with a constraint that depends on an enclosing template parameter must be a definition}}
  template <class U, class V> friend U f4(T x) requires(sizeof(x) > 1); // expected-error {{friend declaration with a constraint that depends on an enclosing template parameter must be a definition}}
};
}

// Constraints that are written differently make different friends, also if they are the same for the instance.
namespace same_after_substitution {
template <class T> concept Small = sizeof(T) <= 4;
template <class T> struct Id { using type = T; };
template <class T> struct A {
  template <class U> friend int f(const A &, U) requires Small<T> { return 1; }
  template <class U> friend int f(const A &, U) requires Small<typename Id<T>::type> { return 2; }
  friend int g(const A &) requires Small<T> { return 1; }
  friend int g(const A &) requires Small<typename Id<T>::type> { return 2; }
  friend int h(const A &a) requires Small<T> { return 1; }
  friend int h(const A &b) requires Small<T> { return 2; } // expected-error {{redefinition of 'h'}}
};
A<int> a; // expected-note {{requested here}}
} // namespace same_after_substitution
