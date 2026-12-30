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
