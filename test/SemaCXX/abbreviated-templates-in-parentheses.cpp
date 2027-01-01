// RUN: %S/Inputs/verify.py %s -std=c++20
// expected-no-diagnostics
// Abbreviated function templates whose declarator is in parentheses.
template <class T> concept Any = true;
int (&array(auto))[3];
int (*pointer(Any auto, auto...))(long);
int *(*(*nested(auto))(int))[2];
auto (max)(auto a, auto b) { return a; }
static_assert(__is_same(decltype(array(1)), int (&)[3]) && __is_same(decltype(pointer(1, 2, 3)), int (*)(long)));
static_assert(__is_same(decltype(nested(1)), int *(*(*)(int))[2]) && __is_same(decltype((max)('a', 1)), char));
template <class T> struct A {
  T (&member(auto))[2];
  template <class U> static T (*both(U, auto))(U);
  friend T (&other(A, auto))[4] { throw 1; }
};
template <class T> T (&A<T>::member(auto))[2] { throw 1; }
static_assert(__is_same(decltype(A<char>().member(1)), char (&)[2]) && __is_same(decltype(A<int>::both(1L, 2)), int (*)(long)));
static_assert(sizeof(other(A<char>(), 1)) == 4);
