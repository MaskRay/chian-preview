// RUN: %S/Inputs/verify.py %s -std=c++20
// Deleted destructors in operands that are not evaluated
template<class T> struct A { ~A() = delete; int m; };
template<class T> auto h() -> A<T>;
template<class T> auto i(T) -> T;
int j(const A<int> &);
using T1 = decltype(h<int>());
using T2 = decltype((h<int>()));
using T3 = decltype(i(h<int>())); // expected-error {{attempt to use a deleted function}}
using T4 = decltype(j(h<int>())); // expected-error {{attempt to use a deleted function}}
using T5 = decltype(0, h<int>());
using T6 = decltype(h<int>(), 0); // expected-error {{attempt to use a deleted function}}
using T7 = decltype(h<int>().m); // expected-error {{attempt to use a deleted function}}
int s = sizeof(h<int>()); // expected-error {{attempt to use a deleted function}}
int n = noexcept(h<int>()); // expected-error {{attempt to use a deleted function}}
using Ta = decltype(static_cast<const A<int>&>(h<int>())); // expected-error {{attempt to use a deleted function}}
using Tb = decltype(new A<int>);
using Tc = decltype(true ? h<int>() : h<int>()); // expected-error {{attempt to use a deleted function}}
