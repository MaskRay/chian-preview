// An explicit instantiation needs a definition somewhere in the file.
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
namespace n0 { template <class T> void f(T); template void f<int>(int); } // expected-error {{explicit instantiation of undefined function template 'f'}}
namespace n1 { template <class T> void f(T); template void f(int); } // expected-error {{explicit instantiation of undefined function template 'f'}}
namespace n2 { template <class T> void f(T); template void f(int); template <class T> void f(T) {} }
namespace n3 { template <class T> void f(T); extern template void f(int); }
namespace n4 { template <class T> void f(T); extern template void f(int); template void f(int); } // expected-error {{explicit instantiation of undefined function template 'f'}}
namespace n5 { template <class T> void f(T) {} extern template void f(int); template void f(int); }
namespace n6 { template <class T> void f(T) = delete; template void f(int); }
namespace n7 { template <class T> void f(T); template <> void f(int); template void f(int); }
namespace n8 { template <class T> void f(T); template <> void f(int) {} template void f(int); }
namespace n9 { template <class T> struct S { void f(); }; template void S<int>::f(); } // expected-error {{explicit instantiation of undefined member function 'f' of class template 'n9::S<int>'}}
namespace n10 { template <class T> struct S { void f(); }; template struct S<int>; }
namespace n11 { template <class T> struct S { void f(); }; template void S<int>::f(); template <class T> void S<T>::f() {} }
namespace n12 { template <class T> struct S { S(); ~S(); operator int(); S &operator=(const S &); }; template S<int>::S(); template S<int>::~S(); template S<int>::operator int(); template S<int> &S<int>::operator=(const S<int> &); } // expected-error {{explicit instantiation of undefined member function 'S' of class template 'n12::S<int>'}} // expected-error {{explicit instantiation of undefined member function 'operator int' of class template 'n12::S<int>'}} // expected-error {{explicit instantiation of undefined member function 'operator=' of class template 'n12::S<int>'}} // expected-error {{explicit instantiation of undefined member function '~S' of class template 'n12::S<int>'}}
namespace n13 { template <class T> struct S { S() = default; ~S() = default; S &operator=(const S &) = default; }; template S<int>::S(); template S<int>::~S(); template S<int> &S<int>::operator=(const S<int> &); }
namespace n14 { template <class T> struct S { S(); }; template S<int>::S(); template <class T> S<T>::S() = default; }
namespace n15 { template <class T> struct S { template <class U> void g(U); }; template void S<int>::g<char>(char); } // expected-error {{explicit instantiation of undefined function template 'g'}}
namespace n16 { template <class T> struct S { template <class U> void g(U); }; template void S<int>::g(char); } // expected-error {{explicit instantiation of undefined function template 'g'}}
namespace n17 { template <class T> struct S { static int v; }; template int S<int>::v; } // expected-error {{explicit instantiation of undefined static data member 'v' of class template 'n17::S<int>'}}
namespace n18 { template <class T> struct S { static int v; }; template <class T> int S<T>::v = 1; template int S<int>::v; }
namespace n19 { template <class T> struct S { static int v; }; template int S<int>::v; template <class T> int S<T>::v = 1; }
namespace n20 { template <class T> struct S { static const int v = 1; }; template const int S<int>::v; } // expected-error {{explicit instantiation of undefined static data member 'v' of class template 'n20::S<int>'}}
namespace n21 { template <class T> struct S { static constexpr int v = 1; }; template const int S<int>::v; }
namespace n22 { template <class T> struct S { static inline int v = 1; }; template int S<int>::v; }
namespace n23 { template <class T> struct S { template <class U> static int v; }; template int S<int>::v<int>; } // expected-error {{explicit instantiation of undefined variable template 'n23::S<int>::v<int>'}}
namespace n24 { template <class T> int v; template int v<int>; }
namespace n25 { template <class T> extern int v; template int v<int>; } // expected-error {{explicit instantiation of undefined variable template '}}
namespace n26 { template <class T> extern int v; template int v<int>; template <class T> int v = 1; }
namespace n27 { template <class T> struct S; template struct S<int>; } // expected-error {{explicit instantiation of undefined template 'n27::S<int>'}}
namespace n28 { template <class T> struct S; template struct S<int>; template <class T> struct S {}; } // expected-error {{explicit instantiation of undefined template 'n28::S<int>'}}
namespace n29 { template <class T> struct S { struct I; }; template struct S<int>::I; } // expected-error {{explicit instantiation of undefined member class 'I' of class template 'n29::S<int>'}}
namespace n30 { template <class T> struct S { struct I { void f(); }; }; template struct S<int>::I; }
namespace n31 { template <class T> struct S { struct I { void f(); }; }; template void S<int>::I::f(); } // expected-error {{explicit instantiation of undefined member function 'f' of class template 'n31::S<int>::I'}}
namespace n32 { template <class T> struct S { struct I { void f(); }; }; template void S<int>::I::f(); template <class T> void S<T>::I::f() {} }
namespace n33 { template <class T> struct S { enum class E; }; template enum S<int>::E; } // expected-error {{enumerations cannot be explicitly instantiated}}
namespace n34 { template <class T> struct S { friend void g(S) {} }; template struct S<int>; }
namespace n35 { namespace N { template <class T> void f(T); template <class T> struct S { void f(); }; } template void N::f(int); template void N::S<int>::f(); } // expected-error {{explicit instantiation of undefined function template 'f'}} // expected-error {{explicit instantiation of undefined member function 'f' of class template 'n35::N::S<int>'}}
namespace n36 { template <class T> constexpr int f(T); template int f(int); } // expected-error {{explicit instantiation of undefined function template 'f'}}
namespace n37 { template <class T> inline void f(T); template void f(int); } // expected-error {{explicit instantiation of undefined function template 'f'}}
namespace n38 { template <class T> void f(T); void f(int); template void f(int); } // expected-error {{explicit instantiation of undefined function template 'f'}}
namespace n39 { template <class T> void f(T); template void f(int); void g() { f(1); } } // expected-error {{explicit instantiation of undefined function template 'f'}}
namespace n40 { template <class T> void f(T) { h(T()); } template <class T> void h(T); namespace M { struct X {}; void h(X); } template void f(M::X); }
namespace n41 { template <class T> auto f(T); template auto f(int); } // expected-error {{explicit instantiation of undefined function template 'f'}}
namespace n42 { template <class T> auto f(T) { return 1; } template auto f(int); }
namespace n44 { template <class... T> void f(T...); template void f(int, char); } // expected-error {{explicit instantiation of undefined function template 'f'}}
namespace n45 { template <class T> void f(T) requires true; template void f<int>(int); } // expected-error {{explicit instantiation of undefined function template 'f'}}
