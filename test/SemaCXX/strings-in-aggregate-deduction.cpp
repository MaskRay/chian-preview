// [over.match.class.deduct]/1.9: a string literal for an array member is taken by a reference to an array of const
// elements. Without braces it is never an element of the array. clang and g++ refuse these.
// RUN: lamvil++ -std=c++20 -fno-clang -fsyntax-only %s
template <class T> struct A { T a[2]; int n; };
template <class T> struct B { const T a[4]; T t; };
A a("x", 1);
static_assert(__is_same(decltype(a), A<char>) && __is_same(decltype(A("x")), A<char>));
static_assert(__is_same(decltype(A(u"x", 1)), A<char16_t>));
static_assert(__is_same(decltype(B("xyz", 'c')), B<char>));
