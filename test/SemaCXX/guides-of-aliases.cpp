// RUN: %S/Inputs/verify.py %s -std=c++20
// Deduction guides of an alias template whose parameter only the class tells, as Id<T>::type is not deduced.
template <class T> struct Id { using type = T; };
template <class T, class U> struct Pair { T t; U u; };
template <class T, class U> Pair(T, U) -> Pair<typename Id<T>::type, U>;
template <class T> using WithInt = Pair<T, int>;
template <class T> using Pointer = Pair<T *, int>;
static_assert(__is_same(decltype(WithInt(2L, 3)), Pair<long, int>));
// The alias sets U: the second argument is converted.
static_assert(__is_same(decltype(WithInt('a', 3L)), Pair<char, int>));
static_assert(__is_same(decltype(Pointer((int *)0, 3L)), Pair<int *, int>));
WithInt text(2, "text"); // expected-error {{no viable constructor or deduction guide for deduction of template arguments of 'WithInt'}}
Pointer number(2, 3); // expected-error {{no viable constructor or deduction guide for deduction of template arguments of 'Pointer'}}
template <class T, class U, class V> struct Three { T t; U u; V v; };
template <class T, class U, class V> Three(T, U, V) -> Three<typename Id<T>::type, U, V>;
template <class T, class V> using SameEnd = Three<T, V, V>;
static_assert(__is_same(decltype(SameEnd(1, 2L, 3L)), Three<int, long, long>));
