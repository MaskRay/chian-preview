// RUN: %S/Inputs/verify.py %s -std=c++20
// Deduction guides that are explicit
template<typename T> struct A { A(T); };
template<typename T> explicit A(T*) -> A<T**>;
explicit A(char) -> A<int>;
int *p; A b = p; A c = 'a'; A d('a');
template <class T, class U> constexpr bool same = __is_same(T, U);
static_assert(same<decltype(b), A<int*>>);
static_assert(same<decltype(c), A<char>>); static_assert(same<decltype(d), A<int>>);
A e = {p}; // expected-error {{class template argument deduction for 'A' selected an explicit deduction guide for copy-list-initialization}}
A f = {'a'}; // expected-error {{class template argument deduction for 'A' selected an explicit deduction guide for copy-list-initialization}}

// What a guide cannot be
template <class T> struct B { template <class U> B(U); };
template <class T> static B(T) -> B<T>; // expected-error {{deduction guide cannot be declared 'static'}}
template <class T> inline B(T *) -> B<T>; // expected-error {{deduction guide cannot be declared 'inline'}}
template <class T> constexpr B(T **) -> B<T>; // expected-error {{deduction guide cannot be declared 'constexpr'}}
extern B(char) -> B<int>; // expected-error {{deduction guide cannot be declared 'extern'}}
template <class T> B(T &) -> B<T> {} // expected-error {{deduction guide cannot have a function definition}}
B(long) -> B<int> = delete; // expected-error {{deduction guide cannot have a function definition}}
B(short) -> B<int>;

struct InheritedBase {
  InheritedBase(int);
  template <class T> InheritedBase(T);
};
template <class T = int> struct InheritedDerived : InheritedBase {
  using InheritedBase::InheritedBase;
};
InheritedDerived inherited_d(1);
