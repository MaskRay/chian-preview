// RUN: %S/Inputs/verify.py %s -std=c++17
// Attributes for the visibility that differ
#define V(x) __attribute__((visibility(#x)))
template <class T> struct V(hidden) A { T f(); };
extern template struct V(default) A<int>;
template struct A<int>;
template <class T> struct V(default) B { T f(); };
extern template struct B<int>;
template struct V(hidden) B<int>;
template <class T> struct C { T f(); };
extern template struct V(default) C<int>;
extern template struct V(hidden) C<int>;
template struct V(protected) C<int>;
template <> struct V(hidden) B<char>;
template <> struct V(default) B<char>;
template <class T> struct V(hidden) B; // expected-error {{visibility does not match previous declaration}}
template <> struct C<char> { V(default) static const char value[]; };
const char C<char>::value[] = "x";
V(default) extern const char C<char>::*unused;
#pragma GCC visibility push(hidden)
void V(default) f1();
void f2();
#pragma GCC visibility pop
void f1();
void V(hidden) f1(); // expected-error {{visibility does not match previous declaration}}
