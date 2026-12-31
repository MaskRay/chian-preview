// RUN: %S/Inputs/verify.py %s -std=c++20
extern inline int a; // expected-error {{inline variable 'a' is not defined}}
int use_a() { return a; }
extern inline thread_local int b; // expected-error {{inline variable 'b' is not defined}}
int *use_b() { return &b; }
namespace N { extern inline const int c; } // expected-error {{inline variable 'N::c' is not defined}}
const int *use_c() { return &N::c; }

extern inline int defined, unused, size_only;
int use_defined() { return defined; }
inline int defined = 3;
int size = sizeof(size_only);
template <class T> void uninstantiated() { (void)sizeof(unused); }
struct S {
  static inline int i;
  static constexpr int j = 1;
  static const int k;
};
const int *use_s() { return S::i ? &S::j : &S::k; }
template <class T> struct P { static inline T t; static T u; };
int use_p() { return P<int>::t + P<int>::u; }
template <class T> extern inline T variable;
int use_variable() { return variable<int>; }
