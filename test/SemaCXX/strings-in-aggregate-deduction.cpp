// [over.match.class.deduct]/1.5.3 and /1.9: a string literal for an array member with a dependent element type stands
// for the whole array, and a reference to an array of const elements takes it. clang and g++ take the string for the
// first element in braces, and refuse it in parentheses.
// RUN: not lamvil++ -std=c++20 -fno-clang -fsyntax-only %s 2>&1 | FileCheck %s --implicit-check-not=error:
template <class T> struct A { T a[2]; int n; };
template <class T> struct B { const T a[4]; T t; };
A a("x", 1);
static_assert(__is_same(decltype(a), A<char>) && __is_same(decltype(A("x")), A<char>));
static_assert(__is_same(decltype(A{"x"}), A<char>) && __is_same(decltype(A{u"x", 1}), A<char16_t>));
static_assert(__is_same(decltype(B("xyz", 'c')), B<char>) && __is_same(decltype(B{"xyz", 'c'}), B<char>));
static_assert(__is_same(decltype(A{{"x", "yz"}}), A<const char *>));
// CHECK: [[#@LINE+1]]:3: error: no viable constructor or deduction guide for deduction of template arguments of 'A'
A b{"x", "yz"};
// A value-dependent bound is deduced from the string.
template <class T, int N> struct C { T a[N]; };
static_assert(__is_same(decltype(C{"xyz"}), C<char, 4>));
// The element type of the class template counts, not that of the alias.
template <class T, class U> struct Pair { T elements[3]; U other; };
template <class U> using CharPair = Pair<char, U>;
static_assert(__is_same(decltype(CharPair{"ab", 1}), Pair<char, int>));
// Pointers and arrays are no characters, so each string is an element. This deviates from /1.5.3, as clang and g++ do.
template <class T> struct Pointers { T *a[2]; int n; };
static_assert(__is_same(decltype(Pointers{"x", "yz", 1}), Pointers<const char>));
template <class T> struct Arrays { T a[2][3]; };
static_assert(__is_same(decltype(Arrays{"x", "yz"}), Arrays<const char *>));
